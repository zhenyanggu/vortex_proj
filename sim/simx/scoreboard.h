// Copyright © 2019-2023
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once

#include "instr_trace.h"
#include <unordered_map>
#include <vector>

namespace vortex {

class Scoreboard {
public:

	struct reg_use_t {
		RegType  reg_type;
		uint32_t reg_id;
		FUType   fu_type;
		OpType   op_type;
		uint64_t uuid;
	};

	Scoreboard(const Arch &arch)
	: in_use_regs_(arch.num_warps())
	, long_time_regs_(arch.num_warps()) {
		for (auto& in_use_reg : in_use_regs_) {
			in_use_reg.resize((int)RegType::Count);
		}
		for (auto& long_time_reg : long_time_regs_) {
			long_time_reg.resize((int)RegType::Count);
		}
		this->reset();
	}

	void reset() {
		for (auto& in_use_reg : in_use_regs_) {
			for (auto& mask : in_use_reg) {
				mask.reset();
			}
		}
		for (auto& long_time_reg : long_time_regs_) {
			for (auto& mask : long_time_reg) {
				mask.reset();
			}
		}
		owners_.clear();
	}

	bool in_use(instr_trace_t* trace) const {
		if (trace->wb) {
			assert(trace->dst_reg.type != RegType::None);
			if (in_use_regs_.at(trace->wid).at((int)trace->dst_reg.type).test(trace->dst_reg.idx)) {
				return true;
			}
		}
		for (uint32_t i = 0; i < trace->src_regs.size(); ++i) {
			if (trace->src_regs[i].type != RegType::None) {
				if (in_use_regs_.at(trace->wid).at((int)trace->src_regs[i].type).test(trace->src_regs[i].idx)) {
					return true;
				}
			}
		}
		return false;
	}

	std::vector<reg_use_t> get_uses(instr_trace_t* trace) const {
		std::vector<reg_use_t> out;
		if (trace->wb) {
			assert(trace->dst_reg.type != RegType::None);
			if (in_use_regs_.at(trace->wid).at((int)trace->dst_reg.type).test(trace->dst_reg.idx)) {
				uint32_t reg_id = get_reg_id(trace->dst_reg, trace->wid);
				auto owner = owners_.at(reg_id);
				out.push_back({trace->dst_reg.type, trace->dst_reg.idx, owner->fu_type, owner->op_type, owner->uuid});
			}
		}
		for (uint32_t i = 0; i < trace->src_regs.size(); ++i) {
			if (trace->src_regs[i].type != RegType::None) {
				if (in_use_regs_.at(trace->wid).at((int)trace->src_regs[i].type).test(trace->src_regs[i].idx)) {
					uint32_t reg_id = get_reg_id(trace->src_regs[i], trace->wid);
					auto owner = owners_.at(reg_id);
					out.push_back({trace->src_regs[i].type, trace->src_regs[i].idx, owner->fu_type, owner->op_type, owner->uuid});
				}
			}
		}
		return out;
	}

	void reserve(instr_trace_t* trace) {
		uint32_t reg_id = get_reg_id(trace->dst_reg, trace->wid);
		assert(trace->wb);
		in_use_regs_.at(trace->wid).at((int)trace->dst_reg.type).set(trace->dst_reg.idx);
		// Mark as long-latency if this is an LSU instruction
		if (trace->fu_type == FUType::LSU) {
			long_time_regs_.at(trace->wid).at((int)trace->dst_reg.type).set(trace->dst_reg.idx);
		}
		assert(owners_.count(reg_id) == 0);
		owners_[reg_id] = trace;
	}

	void release(instr_trace_t* trace) {
		uint32_t reg_id = get_reg_id(trace->dst_reg, trace->wid);
		assert(trace->wb);
		assert(in_use_regs_.at(trace->wid).at((int)trace->dst_reg.type).test(trace->dst_reg.idx));
		in_use_regs_.at(trace->wid).at((int)trace->dst_reg.type).reset(trace->dst_reg.idx);
		// Clear long-latency marking if this is an LSU instruction
		if (trace->fu_type == FUType::LSU) {
			long_time_regs_.at(trace->wid).at((int)trace->dst_reg.type).reset(trace->dst_reg.idx);
		}
		assert(owners_.count(reg_id) != 0);
		owners_.erase(reg_id);
	}

	bool has_long_dep(instr_trace_t* trace) const {
		// Check destination register (WAW dependency)
		if (trace->wb) {
			if (long_time_regs_.at(trace->wid).at((int)trace->dst_reg.type).test(trace->dst_reg.idx)) {
				return true;
			}
		}
		// Check all source registers (RAW dependency)
		for (const auto& src : trace->src_regs) {
			if (src.type != RegType::None) {
				if (long_time_regs_.at(trace->wid).at((int)src.type).test(src.idx)) {
					return true;
				}
			}
		}
		return false;
	}

private:

  static uint32_t get_reg_id(const RegOpd& reg, uint32_t wid) {
    return (wid << RegOpd::ID_BITS) | reg.id();
  }

	std::vector<std::vector<RegMask>> in_use_regs_;
	std::vector<std::vector<RegMask>> long_time_regs_;
	std::unordered_map<uint32_t, instr_trace_t*> owners_;
};

}
