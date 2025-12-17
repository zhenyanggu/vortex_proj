ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := kernel_stream_gto_win

SRC_DIR := $(VORTEX_HOME)/tests/regression/$(PROJECT)

SRCS := $(SRC_DIR)/main.cpp

VX_SRCS := $(SRC_DIR)/kernel.cpp

# 纯写流式：数据远超 16KB，且无 load->use 依赖来触发 TwoLevel 的 eviction
OPTS ?= -n131072

include ../common.mk
