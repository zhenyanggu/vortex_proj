ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := kernel_latency_tl_win

SRC_DIR := $(VORTEX_HOME)/tests/regression/$(PROJECT)

SRCS := $(SRC_DIR)/main.cpp

VX_SRCS := $(SRC_DIR)/kernel.cpp

# 默认参数：
# -n6144: 6144 ints = 24KB 工作集 (4 warps * 6KB)
# -i20000: 放大 cache hit/miss 差异
# -s17: 指针追踪步长（元素数），尽量破坏空间局部性
OPTS ?= -n6144 -i20000 -s17

include ../common.mk
