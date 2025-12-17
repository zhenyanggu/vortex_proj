#include <vx_spawn.h>
#include "common.h"

void kernel_body(kernel_arg_t* __UNIFORM__ arg) {
	auto src0_ptr = reinterpret_cast<TYPE*>(arg->src0_addr);
	auto src1_ptr = reinterpret_cast<TYPE*>(arg->src1_addr);
	auto dst_ptr  = reinterpret_cast<TYPE*>(arg->dst_addr);
	
    // GTO > TL: Cache Thrashing with ILP
    // 8 Warps. Cache 4KB.
    // Each warp accesses 2KB.
    // W0+W1 > Cache.
    // GTO: Issues Load. Has ILP (ALU ops). Stays on W0. W0 fits.
    // TL: Issues Load. Evicts W0 (Policy). Runs W1. W1 trashes W0.
    
    int idx = blockIdx.x;
    int warp_id = idx / 4;
    int lane_id = idx % 4;
    
    int chunk_size = 512; // 2KB
    int stride = 1024; // 4KB
    int base_offset = warp_id * stride;
    
    int loop_limit = chunk_size / 4;

    for (int i = 0; i < loop_limit; ++i) {
        int final_idx = base_offset + i * 4 + lane_id; 
        if (final_idx < arg->num_points) {
            TYPE a = src0_ptr[final_idx];
            TYPE b = src1_ptr[final_idx];
            
            // Artificial ILP to keep GTO on this warp
            // Independent ALU ops
            TYPE c = a * b;
            c += idx;
            c ^= 0xDEADBEEF;
            c = (c << 1) | (c >> 31);
            c += b;
            c *= 3;
            
            dst_ptr[final_idx] = c;
        }
    }
}

int main() {
	kernel_arg_t* arg = (kernel_arg_t*)csr_read(VX_CSR_MSCRATCH);
	return vx_spawn_threads(1, &arg->num_tasks, nullptr, (vx_kernel_func_cb)kernel_body, arg);
}
