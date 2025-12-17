#include <vx_spawn.h>
#include "common.h"

// 强制定义 TYPE 为 uint32_t 以处理 Packed FP16
#ifndef TYPE
#define TYPE uint32_t
#endif

void kernel_body(kernel_arg_t* __UNIFORM__ arg) {
    // 1. 获取当前线程 ID
    int tid = blockIdx.x;

    // 2. 边界检查
    if (tid >= arg->num_points) return;

    // 3. 指针转换 (作为 uint32_t 读取)
    auto src0_ptr = reinterpret_cast<TYPE*>(arg->src0_addr);
    auto src1_ptr = reinterpret_cast<TYPE*>(arg->src1_addr);
    auto dst_ptr  = reinterpret_cast<TYPE*>(arg->dst_addr);

    // 4. 准备数据
    TYPE a = src0_ptr[tid];
    TYPE b = src1_ptr[tid];
    TYPE res;

    // 5. 调用自定义指令 FADD.2H
    // Opcode: 0x53 (FP)
    // Funct3: 0 (RM)
    // Funct7: 0x02 (你的解码器定义的 Packed FP16)
    // 约束 "f": 告诉编译器将 uint32_t 数据放入浮点寄存器 (f0-f31)
    asm volatile (
        ".insn r 0x53, 0, 0x02, %0, %1, %2" 
        : "=f"(res)   // 输出 -> 浮点寄存器
        : "f"(a),     // 输入 <- 浮点寄存器
          "f"(b)
    );

    // 6. 写回结果
    dst_ptr[tid] = res;
}

int main() {
    kernel_arg_t* arg = (kernel_arg_t*)csr_read(VX_CSR_MSCRATCH);
    // 启动 kernel
    return vx_spawn_threads(1, &arg->num_points, nullptr, (vx_kernel_func_cb)kernel_body, arg);
}