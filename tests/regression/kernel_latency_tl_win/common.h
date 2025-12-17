#ifndef _COMMON_H_
#define _COMMON_H_

#include <stdint.h>

#ifndef TYPE
#define TYPE int
#endif

typedef struct {
  uint32_t num_tasks;
  uint32_t num_points;
  uint32_t iters;
  uint32_t stride;
  uint64_t src0_addr;
  uint64_t dst_addr;
} kernel_arg_t;

#endif
