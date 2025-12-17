#include <iostream>
#include <fstream>
#include <unistd.h>
#include <string.h>
#include <vector>
#include <vortex.h>
#include "common.h"

#define RT_CHECK(_expr)                                         \
   do {                                                         \
     int _ret = _expr;                                          \
     if (0 == _ret)                                             \
       break;                                                   \
     printf("Error: '%s' returned %d!\n", #_expr, (int)_ret);   \
	 cleanup();			                                              \
     exit(-1);                                                  \
   } while (false)

///////////////////////////////////////////////////////////////////////////////

const char* kernel_file = "kernel.vxbin";
uint32_t count = 8192; // 32KB total

vx_device_h device = nullptr;
vx_buffer_h src0_buffer = nullptr;
vx_buffer_h src1_buffer = nullptr;
vx_buffer_h dst_buffer = nullptr;
vx_buffer_h krnl_buffer = nullptr;
vx_buffer_h args_buffer = nullptr;
kernel_arg_t kernel_arg = {};

static void show_usage() {
   std::cout << "Vortex Kernel Locality Test." << std::endl;
   std::cout << "Usage: [-k: kernel] [-n words] [-h: help]" << std::endl;
}

static void parse_args(int argc, char **argv) {
   int c;
   while ((c = getopt(argc, argv, "n:k:h")) != -1) {
     switch (c) {
     case 'n':
       count = atoi(optarg);
       break;
     case 'k':
       kernel_file = optarg;
       break;
     case 'h':
       show_usage();
       exit(0);
       break;
     default:
       show_usage();
       exit(-1);
     }
   }
}

void cleanup() {
  if (device) {
    vx_mem_free(src0_buffer);
    vx_mem_free(src1_buffer);
    vx_mem_free(dst_buffer);
    vx_mem_free(krnl_buffer);
    vx_mem_free(args_buffer);
    vx_dev_close(device);
  }
}

int main(int argc, char *argv[]) {
  // parse arguments
  parse_args(argc, argv);

  std::cout << "Running Kernel Locality Test with " << count << " points..." << std::endl;

  // open device connection
  std::cout << "open device connection" << std::endl;
  RT_CHECK(vx_dev_open(&device));

  uint64_t num_cores, num_warps, num_threads;
  RT_CHECK(vx_dev_caps(device, VX_CAPS_NUM_CORES, &num_cores));
  RT_CHECK(vx_dev_caps(device, VX_CAPS_NUM_WARPS, &num_warps));
  RT_CHECK(vx_dev_caps(device, VX_CAPS_NUM_THREADS, &num_threads));

  uint32_t total_threads = num_cores * num_warps * num_threads;
  std::cout << "number of threads: " << total_threads << std::endl;

  uint32_t alloc_size = count * sizeof(TYPE);

  std::cout << "allocate device memory" << std::endl;
  RT_CHECK(vx_mem_alloc(device, alloc_size, VX_MEM_READ, &src0_buffer));
  RT_CHECK(vx_mem_alloc(device, alloc_size, VX_MEM_READ, &src1_buffer));
  RT_CHECK(vx_mem_alloc(device, alloc_size, VX_MEM_WRITE, &dst_buffer));

  std::cout << "allocate host memory" << std::endl;
  std::vector<TYPE> h_src0(count);
  std::vector<TYPE> h_src1(count);
  std::vector<TYPE> h_dst(count);

  for (uint32_t i = 0; i < count; ++i) {
    h_src0[i] = static_cast<TYPE>(i);
    h_src1[i] = static_cast<TYPE>(i);
  }

  std::cout << "upload source buffer0" << std::endl;
  RT_CHECK(vx_copy_to_dev(src0_buffer, h_src0.data(), 0, alloc_size));

  std::cout << "upload source buffer1" << std::endl;
  RT_CHECK(vx_copy_to_dev(src1_buffer, h_src1.data(), 0, alloc_size));

  std::cout << "upload kernel" << std::endl;
  RT_CHECK(vx_upload_kernel_file(device, kernel_file, &krnl_buffer));

  std::cout << "upload kernel arguments" << std::endl;
  {
    kernel_arg.num_tasks = 32;
    kernel_arg.num_points = count;
    RT_CHECK(vx_mem_address(src0_buffer, &kernel_arg.src0_addr));
    RT_CHECK(vx_mem_address(src1_buffer, &kernel_arg.src1_addr));
    RT_CHECK(vx_mem_address(dst_buffer, &kernel_arg.dst_addr));
    RT_CHECK(vx_mem_alloc(device, sizeof(kernel_arg_t), VX_MEM_READ, &args_buffer));
    RT_CHECK(vx_copy_to_dev(args_buffer, &kernel_arg, 0, sizeof(kernel_arg_t)));
  }

  std::cout << "start device" << std::endl;
  uint32_t num_spawn_threads = 32; // Only need 32 threads (8 warps * 4 threads) to drive the test
  RT_CHECK(vx_start(device, krnl_buffer, args_buffer));
  // Note: vx_start executes the kernel. But wait, vx_start takes arguments?
  // The original code was:
  // return vx_spawn_threads(1, &arg->num_points, nullptr, (vx_kernel_func_cb)kernel_body, arg);
  // in kernel.cpp main().
  
  // Wait, main.cpp calls vx_start.
  // kernel.cpp has its own main() which calls vx_spawn_threads.
  // The kernel binary (vxbin) contains the kernel.cpp main().
  // So vx_start starts the processor, which runs kernel.cpp main().
  // kernel.cpp main() reads args and calls vx_spawn_threads.
  
  // So I need to modify kernel.cpp to spawn 32 threads!
  // Not main.cpp (host).

  std::cout << "wait for completion" << std::endl;
  RT_CHECK(vx_ready_wait(device, VX_MAX_TIMEOUT));

  std::cout << "download destination buffer" << std::endl;
  RT_CHECK(vx_copy_from_dev(h_dst.data(), dst_buffer, 0, alloc_size));

  std::cout << "verify result" << std::endl;
  int errors = 0;

  // Host simulation to determine expected values and written indices
  std::vector<bool> written(count, false);
  std::vector<TYPE> h_ref(count);
  
  uint32_t num_tasks = 32;
  for (uint32_t idx = 0; idx < num_tasks; ++idx) {
      int warp_id = idx / 4;
      int lane_id = idx % 4;
      
      int chunk_size = 512; // 2KB (512 ints)
      int stride = 1024; // 4KB (1024 ints)
      int base_offset = warp_id * stride;
      
      int loop_limit = chunk_size / 4;

      for (int i = 0; i < loop_limit; ++i) {
          int final_idx = base_offset + i * 4 + lane_id; 
          if (final_idx < count) {
              written[final_idx] = true;
              TYPE a = h_src0[final_idx];
              TYPE b = h_src1[final_idx];
              TYPE c = a * b;
              c += idx;
              c ^= 0xDEADBEEF;
              c = (c << 1) | (c >> 31);
              c += b;
              c *= 3;
              h_ref[final_idx] = c;
          }
      }
  }

  for (uint32_t i = 0; i < count; ++i) {
    if (!written[i]) continue; // Skip unwritten indices

    TYPE expected = h_ref[i];
    if (h_dst[i] != expected) {
      if (errors < 100) {
        printf("*** error: [%d] expected=%d, actual=%d\n", i, expected, h_dst[i]);
      }
      ++errors;
    }
  }

  if (errors != 0) {
    std::cout << "Found " << errors << " errors!" << std::endl;
    std::cout << "FAILED!" << std::endl;
    cleanup();
    return -1;
  }

  std::cout << "PASSED!" << std::endl;

  cleanup();

  return 0;
}
