#include <vx_spawn.h>
#include "common.h"

void kernel_body(kernel_arg_t* __UNIFORM__ arg) {
  auto dst_ptr = reinterpret_cast<TYPE*>(arg->dst_addr);
  uint32_t task_id = blockIdx.x;

  // 每个 task 写一条等差序列：i = task_id, task_id + num_tasks, ...
  // 只做 store（无 load），避免触发 scoreboard 的 long_dep 标记。
  for (uint32_t i = task_id; i < arg->num_points; i += arg->num_tasks) {
    dst_ptr[i] = (TYPE)(i + task_id);
  }
}

int main() {
  kernel_arg_t* arg = (kernel_arg_t*)csr_read(VX_CSR_MSCRATCH);
  return vx_spawn_threads(1, &arg->num_tasks, nullptr, (vx_kernel_func_cb)kernel_body, arg);
}
