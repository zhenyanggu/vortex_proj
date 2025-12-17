#include <vx_spawn.h>
#include "common.h"

void kernel_body(kernel_arg_t* __UNIFORM__ arg) {
	auto src0_ptr = reinterpret_cast<TYPE*>(arg->src0_addr);
	auto src1_ptr = reinterpret_cast<TYPE*>(arg->src1_addr);
	auto dst_ptr  = reinterpret_cast<TYPE*>(arg->dst_addr);
    // auto indices_ptr = reinterpret_cast<uint32_t*>(arg->indices_addr);
	
    // TL > GTO: Memory Bandwidth Saturation / Latency Hiding
    // 8 Warps.
    // Random Access (Indirect).
    // GTO: W0 Load -> Stall. W1 Load -> Stall...
    // TL: W0 Load -> Evict. W1 Load -> Evict...
    // Both generate misses.
    // But TL limits active warps to 2.
    // If we make the working set of 2 warps FIT in cache, but 8 warps NOT fit.
    // Then TL wins.
    
    // Current: 8 Warps.
    // Cache 4KB.
    // We need 2 Warps < 4KB. 8 Warps > 4KB.
    // Per Warp: 1KB.
    // 1KB = 256 ints.
    
    int idx = blockIdx.x;
    int warp_id = idx / 4;
    int lane_id = idx % 4;
    
    int chunk_size = 256; // 1KB per warp
    int stride = 1024; // 4KB spacing (Aliasing!)
    int base_offset = warp_id * stride;
    
    // Use a simple linear scan but with aliasing to cause thrashing if all run
    // But fitting if only 2 run.
    
    int loop_limit = chunk_size / 4;

    for (int i = 0; i < loop_limit; ++i) {
        int final_idx = base_offset + i * 4 + lane_id; 
        if (final_idx < arg->num_points) {
             // Read-Modify-Write to ensure dependency
            TYPE val = src0_ptr[final_idx];
            val = val * val + src1_ptr[final_idx]; 
            dst_ptr[final_idx] = val;
        }
    }
}

int main() {
	kernel_arg_t* arg = (kernel_arg_t*)csr_read(VX_CSR_MSCRATCH);
	return vx_spawn_threads(1, &arg->num_tasks, nullptr, (vx_kernel_func_cb)kernel_body, arg);
}
