#include <iostream>
#include <unistd.h>
#include <string.h>
#include <vector>
#include <cmath>
#include <vortex.h>
#include <cstring> // 用于 memcpy
#include "common.h"

// --- 配置部分 ---
#ifdef TYPE
#undef TYPE
#endif
#define TYPE uint32_t  // 强制使用 uint32_t 来存储 Packed FP16 数据

#define RT_CHECK(_expr)                                                 \
   do {                                                                 \
     int _ret = _expr;                                                  \
     if (0 == _ret)                                                     \
       break;                                                           \
     printf("Error: '%s' returned %d!\n", #_expr, (int)_ret);           \
     cleanup();                                                         \
     exit(-1);                                                          \
   } while (false)

// --- FP16 转换辅助函数 ---

inline float f16_to_f32(uint16_t h) {
    uint32_t s = (h >> 15) & 0x1;
    uint32_t e = (h >> 10) & 0x1F;
    uint32_t m = h & 0x3FF;
    if (e == 0) {
        if (m == 0) return s ? -0.0f : 0.0f;
        return (s ? -1.0f : 1.0f) * ldexpf((float)m, -24);
    } else if (e == 31) {
        return m == 0 ? (s ? -INFINITY : INFINITY) : NAN;
    }
    return (s ? -1.0f : 1.0f) * ldexpf((float)(m + 1024), e - 25);
}

inline uint16_t f32_to_f16(float f) {
    uint32_t x;
    std::memcpy(&x, &f, sizeof(float)); // 使用 memcpy 避免 Strict-aliasing 警告
    
    uint32_t s = (x >> 31) & 0x1;
    uint32_t e = (x >> 23) & 0xFF;
    uint32_t m = x & 0x7FFFFF;
    int new_e = (int)e - 127 + 15;
    if (new_e <= 0) return s << 15;
    if (new_e >= 31) return (s << 15) | 0x7C00;
    return (s << 15) | (new_e << 10) | (m >> 13);
}

// --- 比较器 ---

template <typename Type>
class Comparator {};

// 辅助函数：比较单个 float 是否接近
static bool is_close(float ref, float actual, int index, const char* part_name) {
    float diff = std::abs(ref - actual);
    // 宽松的比较逻辑，适应 FP16 精度损失
    // 允许 0.1 的绝对误差 或 1% 的相对误差
    if (diff > 0.1f && diff / (std::abs(ref) + 1e-9) > 0.01f) {
        printf("*** error: [%d] (%s) expected=%f, actual=%f\n", index, part_name, ref, actual);
        return false;
    }
    return true;
}

// uint32_t 特化版本：处理 Packed FP16 (SIMD)
template <>
class Comparator<uint32_t> {
public:
  static const char* type_str() { return "packed float16 (v2f16)"; }

  // 生成：两个随机 FP16 压缩到一个 uint32_t
  // Layout: [High: FP16_1] [Low: FP16_0]
  static uint32_t generate() {
    float r0 = static_cast<float>(rand()) / RAND_MAX;
    float r1 = static_cast<float>(rand()) / RAND_MAX;
    
    uint16_t h0 = f32_to_f16(r0);
    uint16_t h1 = f32_to_f16(r1);
    
    return (static_cast<uint32_t>(h1) << 16) | h0; 
  }

  // 比较：分别提取高低位进行比较
  static bool compare(uint32_t actual_packed, uint32_t ref_packed, int index, int& errors) {
    // Unpack Hardware Result
    uint16_t act_lo_u = actual_packed & 0xFFFF;
    uint16_t act_hi_u = (actual_packed >> 16) & 0xFFFF;
    
    // Unpack Reference Result
    uint16_t ref_lo_u = ref_packed & 0xFFFF;
    uint16_t ref_hi_u = (ref_packed >> 16) & 0xFFFF;

    float act_lo = f16_to_f32(act_lo_u);
    float act_hi = f16_to_f32(act_hi_u);
    float ref_lo = f16_to_f32(ref_lo_u);
    float ref_hi = f16_to_f32(ref_hi_u);

    bool pass = true;
    
    // 检查低位
    if (!is_close(ref_lo, act_lo, index, "LOW")) pass = false;
    // 检查高位
    if (!is_close(ref_hi, act_hi, index, "HIGH")) pass = false;

    if (!pass && errors < 100) {
        printf("    Raw Hex: Expected=0x%08x, Actual=0x%08x\n", ref_packed, actual_packed);
    }
    
    return pass;
  }
};

// --- 全局变量 ---
const char* kernel_file = "kernel.vxbin";
uint32_t size = 1024;

vx_device_h device = nullptr;
vx_buffer_h src0_buffer = nullptr;
vx_buffer_h src1_buffer = nullptr;
vx_buffer_h dst_buffer = nullptr;
vx_buffer_h krnl_buffer = nullptr;
vx_buffer_h args_buffer = nullptr;
kernel_arg_t kernel_arg = {};

static void show_usage() {
   std::cout << "Vortex Packed FP16 Test." << std::endl;
   std::cout << "Usage: [-k: kernel] [-n words] [-h: help]" << std::endl;
}

static void parse_args(int argc, char **argv) {
  int c;
  while ((c = getopt(argc, argv, "n:k:h")) != -1) {
    switch (c) {
    case 'n':
      size = atoi(optarg);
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
  parse_args(argc, argv);
  std::srand(50);

  std::cout << "open device connection" << std::endl;
  RT_CHECK(vx_dev_open(&device));

  uint32_t num_points = size;
  uint32_t buf_size = num_points * sizeof(TYPE); 

  std::cout << "number of points: " << num_points << std::endl;
  std::cout << "data type: " << Comparator<TYPE>::type_str() << std::endl;
  std::cout << "buffer size: " << buf_size << " bytes" << std::endl;

  kernel_arg.num_points = num_points;

  std::cout << "allocate device memory" << std::endl;
  RT_CHECK(vx_mem_alloc(device, buf_size, VX_MEM_READ, &src0_buffer));
  RT_CHECK(vx_mem_address(src0_buffer, &kernel_arg.src0_addr));
  RT_CHECK(vx_mem_alloc(device, buf_size, VX_MEM_READ, &src1_buffer));
  RT_CHECK(vx_mem_address(src1_buffer, &kernel_arg.src1_addr));
  RT_CHECK(vx_mem_alloc(device, buf_size, VX_MEM_WRITE, &dst_buffer));
  RT_CHECK(vx_mem_address(dst_buffer, &kernel_arg.dst_addr));

  std::cout << "dev_src0=0x" << std::hex << kernel_arg.src0_addr << std::endl;
  std::cout << "dev_src1=0x" << std::hex << kernel_arg.src1_addr << std::endl;
  std::cout << "dev_dst=0x" << std::hex << kernel_arg.dst_addr << std::endl;

  std::cout << "allocate host buffers" << std::endl;
  std::vector<TYPE> h_src0(num_points);
  std::vector<TYPE> h_src1(num_points);
  std::vector<TYPE> h_dst(num_points);

  // 生成 Packed 数据
  for (uint32_t i = 0; i < num_points; ++i) {
    h_src0[i] = Comparator<TYPE>::generate();
    h_src1[i] = Comparator<TYPE>::generate();
  }

  std::cout << "upload source buffer0" << std::endl;
  RT_CHECK(vx_copy_to_dev(src0_buffer, h_src0.data(), 0, buf_size));

  std::cout << "upload source buffer1" << std::endl;
  RT_CHECK(vx_copy_to_dev(src1_buffer, h_src1.data(), 0, buf_size));

  std::cout << "Upload kernel binary" << std::endl;
  RT_CHECK(vx_upload_kernel_file(device, kernel_file, &krnl_buffer));

  std::cout << "upload kernel argument" << std::endl;
  RT_CHECK(vx_upload_bytes(device, &kernel_arg, sizeof(kernel_arg_t), &args_buffer));

  std::cout << "start device" << std::endl;
  RT_CHECK(vx_start(device, krnl_buffer, args_buffer));

  std::cout << "wait for completion" << std::endl;
  RT_CHECK(vx_ready_wait(device, VX_MAX_TIMEOUT));

  std::cout << "download destination buffer" << std::endl;
  RT_CHECK(vx_copy_from_dev(h_dst.data(), dst_buffer, 0, buf_size));

  // verify result
  std::cout << "verify result" << std::endl;
  int errors = 0;
  for (uint32_t i = 0; i < num_points; ++i) {
    // --- Step 1: 解包输入源 ---
    uint32_t src0_val = h_src0[i];
    uint32_t src1_val = h_src1[i];

    float a_lo = f16_to_f32(src0_val & 0xFFFF);
    float a_hi = f16_to_f32((src0_val >> 16) & 0xFFFF);

    float b_lo = f16_to_f32(src1_val & 0xFFFF);
    float b_hi = f16_to_f32((src1_val >> 16) & 0xFFFF);
    
    // --- Step 2: 计算 SIMD 参考值 (分别相加) ---
    float ref_lo_f = a_lo + b_lo;
    float ref_hi_f = a_hi + b_hi;
    
    // --- Step 3: 重新 Pack 参考值结果 ---
    uint16_t ref_lo_u = f32_to_f16(ref_lo_f);
    uint16_t ref_hi_u = f32_to_f16(ref_hi_f);

    uint32_t ref_packed = (static_cast<uint32_t>(ref_hi_u) << 16) | ref_lo_u;
    
    // --- Step 4: 对比硬件结果与参考值 ---
    auto cur = h_dst[i];
    if (!Comparator<TYPE>::compare(cur, ref_packed, i, errors)) {
      ++errors;
    }
  }

  std::cout << "cleanup" << std::endl;
  cleanup();

  if (errors != 0) {
    std::cout << "Found " << std::dec << errors << " errors!" << std::endl;
    std::cout << "FAILED!" << std::endl;
    return 1;
  }

  std::cout << "PASSED!" << std::endl;

  return 0;
}