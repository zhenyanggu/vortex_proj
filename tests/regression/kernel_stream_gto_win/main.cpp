#include <iostream>
#include <unistd.h>
#include <stdint.h>
#include <vector>
#include <vortex.h>
#include "common.h"

#define RT_CHECK(_expr)                                         \
   do {                                                         \
     int _ret = _expr;                                          \
     if (0 == _ret)                                             \
       break;                                                   \
     printf("Error: '%s' returned %d!\n", #_expr, (int)_ret);   \
     cleanup();                                                 \
     exit(-1);                                                  \
   } while (false)

static const char* kernel_file = "kernel.vxbin";
static uint32_t count = 131072; // ints

static vx_device_h device = nullptr;
static vx_buffer_h dst_buffer = nullptr;
static vx_buffer_h krnl_buffer = nullptr;
static vx_buffer_h args_buffer = nullptr;
static kernel_arg_t kernel_arg = {};

static void show_usage() {
  std::cout << "Vortex GTO-win Streaming Store Microbenchmark." << std::endl;
  std::cout << "Usage: [-k kernel] [-n words] [-h]" << std::endl;
}

static void parse_args(int argc, char** argv) {
  int c;
  while ((c = getopt(argc, argv, "n:k:h")) != -1) {
    switch (c) {
    case 'n': count = atoi(optarg); break;
    case 'k': kernel_file = optarg; break;
    case 'h': show_usage(); exit(0);
    default: show_usage(); exit(-1);
    }
  }
}

static void cleanup() {
  if (device) {
    vx_mem_free(dst_buffer);
    vx_mem_free(krnl_buffer);
    vx_mem_free(args_buffer);
    vx_dev_close(device);
  }
}

int main(int argc, char* argv[]) {
  parse_args(argc, argv);
  std::cout << "Running GTO-win streaming store: n=" << count << "..." << std::endl;

  RT_CHECK(vx_dev_open(&device));

  uint64_t num_warps = 0, num_threads = 0;
  RT_CHECK(vx_dev_caps(device, VX_CAPS_NUM_WARPS, &num_warps));
  RT_CHECK(vx_dev_caps(device, VX_CAPS_NUM_THREADS, &num_threads));

  uint32_t num_tasks = (uint32_t)(num_warps * num_threads);
  uint32_t alloc_size = count * sizeof(TYPE);

  RT_CHECK(vx_mem_alloc(device, alloc_size, VX_MEM_WRITE, &dst_buffer));

  RT_CHECK(vx_upload_kernel_file(device, kernel_file, &krnl_buffer));

  kernel_arg.num_tasks = num_tasks;
  kernel_arg.num_points = count;
  RT_CHECK(vx_mem_address(dst_buffer, &kernel_arg.dst_addr));

  RT_CHECK(vx_mem_alloc(device, sizeof(kernel_arg_t), VX_MEM_READ, &args_buffer));
  RT_CHECK(vx_copy_to_dev(args_buffer, &kernel_arg, 0, sizeof(kernel_arg_t)));

  RT_CHECK(vx_start(device, krnl_buffer, args_buffer));
  RT_CHECK(vx_ready_wait(device, VX_MAX_TIMEOUT));

  std::vector<TYPE> h_out(count);
  RT_CHECK(vx_copy_from_dev(h_out.data(), dst_buffer, 0, alloc_size));

  // 校验：元素 i 由 task_id = i % num_tasks 写入，值为 i + task_id
  int errors = 0;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t task_id = i % num_tasks;
    TYPE expected = (TYPE)(i + task_id);
    if (h_out[i] != expected) {
      if (errors < 16) {
        printf("*** error: [%u] expected=%d actual=%d\n", i, expected, h_out[i]);
      }
      ++errors;
    }
  }

  if (errors) {
    std::cout << "FAILED! errors=" << errors << std::endl;
    cleanup();
    return -1;
  }

  std::cout << "PASSED!" << std::endl;
  cleanup();
  return 0;
}
