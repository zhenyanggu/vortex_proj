#include <vx_spawn.h>
#include "common.h"

void kernel_body(kernel_arg_t* __UNIFORM__ arg) {
  auto next_ptr = reinterpret_cast<TYPE*>(arg->src0_addr);
  auto out_ptr  = reinterpret_cast<TYPE*>(arg->dst_addr);

  // group_size=1 时，blockIdx.x 等价于“任务 id”，且任务 id 与 (warp, lane) 一一对应
  // task_id = warp_id * num_threads + lane_id
  uint32_t task_id = blockIdx.x;

  uint32_t num_warps   = (uint32_t)vx_num_warps();
  uint32_t num_threads = (uint32_t)vx_num_threads();

  uint32_t warp_id = task_id / num_threads;
  uint32_t lane_id = task_id % num_threads;

  // 期望 num_points 能整除 num_warps*num_threads
  uint32_t per_warp   = arg->num_points / num_warps;
  uint32_t per_thread = per_warp / num_threads;

  uint32_t lane_base = warp_id * per_warp + lane_id * per_thread;

  TYPE ptr = (TYPE)lane_base;
  for (uint32_t i = 0; i < arg->iters; ++i) {
    // 关键：LOAD -> 下一次地址依赖，形成长延迟依赖链
    ptr = next_ptr[ptr];
  }

  // 防止编译器消掉循环，并作为 host 端校验依据
  out_ptr[task_id] = ptr;
}

int main() {
  kernel_arg_t* arg = (kernel_arg_t*)csr_read(VX_CSR_MSCRATCH);
  return vx_spawn_threads(1, &arg->num_tasks, nullptr, (vx_kernel_func_cb)kernel_body, arg);
}
