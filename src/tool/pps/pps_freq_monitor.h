/* SPDX-License-Identifier: MIT */
/*
 * Copyright © 2025 Intel Corporation
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <linux/perf_event.h>
#include <unistd.h>

namespace pps
{

/** @brief Structure to hold PMU information for Intel Xe GPU
 */
struct XePmuInfo {
	std::string name;
	int type;

	std::string events_path;

	XePmuInfo() : type(-1) {}
};

/** @brief Structure to hold frequency counter information
 */
struct FreqCounter {
	int fd;

	std::string name;
	uint64_t config;
	int pmu_type;
	int gt_value;  // GPU tile value (0 or 1)

	FreqCounter() : fd(-1), config(0), pmu_type(-1), gt_value(-1) {}
	~FreqCounter() {
		if (fd >= 0)
			close(fd);
	}

	// Non-copyable but movable
	FreqCounter(const FreqCounter&) = delete;
	FreqCounter &operator = (const FreqCounter &) = delete;
	FreqCounter(FreqCounter && other) noexcept
		: fd(other.fd), name(std::move(other.name)), config(other.config),
		  pmu_type(other.pmu_type), gt_value(other.gt_value) {
		other.fd = -1;
	}
	FreqCounter &operator = (FreqCounter && other) noexcept {
		if (this != &other) {
			if (fd >= 0)
				close(fd);
			fd = other.fd;
			name = std::move(other.name);
			config = other.config;
			pmu_type = other.pmu_type;
			gt_value = other.gt_value;
			other.fd = -1;
		}
		return *this;
	}
};

/** @brief GPU Frequency Monitor using direct perf_event_open syscalls
 *
 * This class provides frequency monitoring capabilities for Intel Xe GPUs
 * by directly interfacing with the Linux perf subsystem, similar to:
 * perf stat -e xe_0000_00_02.0/gt-actual-frequency,gt=0/ -I 200
 *
 * It discovers Intel Xe PMU automatically, configures frequency counters
 * for available GPU tiles (gt=0, gt=1), and provides both raw counter
 * values and frequency readings in MHz.
 */
class FreqMonitor
{
public:
	FreqMonitor();
	~FreqMonitor() = default;

	// Non-copyable but movable
	FreqMonitor(const FreqMonitor&) = delete;
	FreqMonitor &operator = (const FreqMonitor &) = delete;
	FreqMonitor(FreqMonitor &&) = default;
	FreqMonitor &operator = (FreqMonitor &&) = default;

	bool init(void);
	bool is_ready(void) const;
	bool start_monitoring(void);
	bool stop_monitoring(void);
	bool reset_counters(void);
	bool read_frequencies(std::vector < uint64_t > &values);
	size_t get_gt_count(void) const { return counters_.size(); }
	int get_gt_number(size_t index) const;
	const XePmuInfo &get_pmu_info(void) const { return pmu_info_; }
	const FreqCounter *get_counter(size_t index) const;
	int run_monitor(const std::atomic < bool > *shutdown_flag = nullptr);

private:
	bool find_xe_pmu(void);
	bool find_event_config(const std::string &event_name, uint64_t &config, int gt_value);
	bool create_counter(uint64_t config, int gt_value);
	bool enable_counter(FreqCounter &counter);
	bool disable_counter(FreqCounter &counter);
	bool reset_counter(FreqCounter &counter);
	bool read_counter(const FreqCounter &counter, uint64_t &value);
	static bool read_sysfs_int(const std::string &path, int &value);
	static bool read_sysfs_string(const std::string &path, std::string &value);

	XePmuInfo pmu_info_;

	std::vector < FreqCounter > counters_;
	bool initialized_;
	bool monitoring_;
};

} // namespace pps
