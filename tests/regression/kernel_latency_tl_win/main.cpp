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
static uint32_t count = 6144;     // ints
static uint32_t iters = 20000;    // pointer-chase iterations
static uint32_t stride = 17;      // elements

static vx_device_h device = nullptr;
static vx_buffer_h src0_buffer = nullptr;
static vx_buffer_h dst_buffer = nullptr;
static vx_buffer_h krnl_buffer = nullptr;
static vx_buffer_h args_buffer = nullptr;
static kernel_arg_t kernel_arg = {};

static void show_usage() {
  std::cout << "Vortex TL-win Warp-Scheduler Microbenchmark." << std::endl;
  std::cout << "Usage: [-k kernel] [-n words] [-i iters] [-s stride] [-h]" << std::endl;
}

static void parse_args(int argc, char** argv) {
  int c;
  while ((c = getopt(argc, argv, "n:i:s:k:h")) != -1) {
    switch (c) {
    case 'n': count = atoi(optarg); break;
    case 'i': iters = atoi(optarg); break;
    case 's': stride = atoi(optarg); break;
    case 'k': kernel_file = optarg; break;
    case 'h': show_usage(); exit(0);
    default: show_usage(); exit(-1);
    }
  }
}

static void cleanup() {
  if (device) {
    vx_mem_free(src0_buffer);
    vx_mem_free(dst_buffer);
    vx_mem_free(krnl_buffer);
    vx_mem_free(args_buffer);
    vx_dev_close(device);
  }
}

int main(int argc, char* argv[]) {
  parse_args(argc, argv);

  std::cout << "Running TL-win microbenchmark: n=" << count
            << ", iters=" << iters << ", stride=" << stride << "..." << std::endl;

  RT_CHECK(vx_dev_open(&device));

  uint64_t num_cores = 0, num_warps = 0, num_threads = 0;
  RT_CHECK(vx_dev_caps(device, VX_CAPS_NUM_CORES, &num_cores));
  RT_CHECK(vx_dev_caps(device, VX_CAPS_NUM_WARPS, &num_warps));
  RT_CHECK(vx_dev_caps(device, VX_CAPS_NUM_THREADS, &num_threads));

  // 让 group_size=1 模式下恰好激活所有 warps（每 warp 的每 thread 各 1 个 task）
  uint32_t num_tasks = (uint32_t)(num_warps * num_threads);

  // 为了达到“4 warps 总 24KB、2 warps 总 12KB”的阈值设计，
  // 默认希望 num_warps=4, num_threads=4 且 count=6144。
  // 但这里仍做形状校验，防止整除出错。
  if ((count % (num_warps * num_threads)) != 0) {
    std::cerr << "error: n must be divisible by (num_warps*num_threads)" << std::endl;
    cleanup();
    return -1;
  }

  uint32_t alloc_size = count * sizeof(TYPE);
  uint32_t out_size = num_tasks * sizeof(TYPE);

  RT_CHECK(vx_mem_alloc(device, alloc_size, VX_MEM_READ, &src0_buffer));
  RT_CHECK(vx_mem_alloc(device, out_size, VX_MEM_WRITE, &dst_buffer));

  std::vector<TYPE> h_next(count);
  std::vector<TYPE> h_out(num_tasks, -1);

  uint32_t per_warp = count / (uint32_t)num_warps;
  uint32_t per_thread = per_warp / (uint32_t)num_threads;

  // 初始化：每个 warp 有 per_warp ints（~6KB），每个 thread 拥有独立 ring
  for (uint32_t w = 0; w < (uint32_t)num_warps; ++w) {
    uint32_t warp_base = w * per_warp;
    for (uint32_t t = 0; t < (uint32_t)num_threads; ++t) {
      uint32_t lane_base = warp_base + t * per_thread;
      for (uint32_t i = 0; i < per_thread; ++i) {
        uint32_t next = lane_base + ((i + stride) % per_thread);
        h_next[lane_base + i] = (TYPE)next;
      }
    }
  }

  RT_CHECK(vx_copy_to_dev(src0_buffer, h_next.data(), 0, alloc_size));

  RT_CHECK(vx_upload_kernel_file(device, kernel_file, &krnl_buffer));

  kernel_arg.num_tasks = num_tasks;
  kernel_arg.num_points = count;
  kernel_arg.iters = iters;
  kernel_arg.stride = stride;
  RT_CHECK(vx_mem_address(src0_buffer, &kernel_arg.src0_addr));
  RT_CHECK(vx_mem_address(dst_buffer, &kernel_arg.dst_addr));

  RT_CHECK(vx_mem_alloc(device, sizeof(kernel_arg_t), VX_MEM_READ, &args_buffer));
  RT_CHECK(vx_copy_to_dev(args_buffer, &kernel_arg, 0, sizeof(kernel_arg_t)));

  RT_CHECK(vx_start(device, krnl_buffer, args_buffer));
  RT_CHECK(vx_ready_wait(device, VX_MAX_TIMEOUT));

  RT_CHECK(vx_copy_from_dev(h_out.data(), dst_buffer, 0, out_size));

  // 校验
  int errors = 0;
  for (uint32_t task_id = 0; task_id < num_tasks; ++task_id) {
    uint32_t warp_id = task_id / (uint32_t)num_threads;
    uint32_t lane_id = task_id % (uint32_t)num_threads;
    uint32_t lane_base = warp_id * per_warp + lane_id * per_thread;
    uint32_t expected = lane_base + ((uint64_t)iters * (uint64_t)stride) % per_thread;
    if ((uint32_t)h_out[task_id] != expected) {
      if (errors < 16) {
        printf("*** error: task=%u expected=%u actual=%d\n", task_id, expected, h_out[task_id]);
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
