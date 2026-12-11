/*
 * Copyright © 2025 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "pps_freq_monitor.h"
#include "pps.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <thread>
#include <chrono>

#define SYSFS_EVENT_SOURCE_DEVICES "/sys/bus/event_source/devices"

namespace pps
{

/**
 * @brief Wrapper function for the perf_event_open system call
 *
 * This function provides a C++ wrapper around the Linux perf_event_open syscall,
 * which is used to create performance monitoring counters. It enables access to
 * hardware performance counters, software counters, and tracepoints.
 *
 * @param hw_event Pointer to perf_event_attr structure defining the event to monitor
 * @param pid Process ID to monitor (-1 for all processes, 0 for current process)
 * @param cpu CPU to monitor (-1 for all CPUs, specific CPU number otherwise)
 * @param group_fd File descriptor of group leader event (-1 for no grouping)
 * @param flags Additional flags for the syscall (typically 0)
 * @return File descriptor for the created event on success, -1 on error
 *
 */
static long perf_event_open(struct perf_event_attr *hw_event, pid_t pid,
                            int cpu, int group_fd, unsigned long flags) {
    return syscall(__NR_perf_event_open, hw_event, pid, cpu, group_fd, flags);
}

/**
 * @brief Structure for reading perf counter values with timing metadata
 *
 * This structure matches the kernel's perf_event read format when
 * PERF_FORMAT_TOTAL_TIME_ENABLED and PERF_FORMAT_TOTAL_TIME_RUNNING are set.
 * It provides not only the counter value but also timing information.
 */
struct read_format {
    uint64_t value;         /**< The actual counter value */
    uint64_t time_enabled;  /**< How long the counter was enabled (ns) */
    uint64_t time_running;  /**< How long the counter actually ran (ns) */
};

/**
 * @brief Default constructor for FreqMonitor
 *
 * Initializes a new FreqMonitor instance with default state.
 * Sets initialization and monitoring flags to false.
 * Call init() after construction to set up the monitoring system.
 */
FreqMonitor::FreqMonitor() : initialized_(false), monitoring_(false) {
}

/**
 * @brief Initialize the frequency monitoring system
 *
 * Sets up the Intel Xe GPU Performance Monitoring Unit (PMU) and creates
 * frequency counters for available GT (Graphics Technology) tiles.
 * This function discovers the Xe PMU, configures event monitoring for
 * gt-actual-frequency events, and prepares counters for GT0 and GT1 if available.
 *
 * @return true if initialization succeeds and at least one counter is created
 * @return false if PMU discovery fails or no counters can be created
 * @note Single-tile GPUs may only have GT0 available
 */
bool FreqMonitor::init() {
    if (initialized_) {
        return true;
    }

    if (!find_xe_pmu()) {
        PPS_LOG_ERROR("Could not find Intel Xe PMU");
        return false;
    }

    uint64_t config_gt0, config_gt1;

    if (find_event_config("gt-actual-frequency", config_gt0, 0)) {
        if (create_counter(config_gt0, 0)) {
            PPS_LOG("Created frequency counter for GT0");
        }
    }

    if (find_event_config("gt-actual-frequency", config_gt1, 1)) {
        if (create_counter(config_gt1, 1)) {
            PPS_LOG("Created frequency counter for GT1");
        }
    }

    if (counters_.empty()) {
        PPS_LOG_ERROR("No frequency counters could be created");
        return false;
    }

    initialized_ = true;
    PPS_LOG("Initialized with %zu frequency counters", counters_.size());
    return true;
}

/**
 * @brief Check if the frequency monitor is ready for operation
 *
 * Verifies that the monitor has been successfully initialized and has
 * at least one functional frequency counter available.
 *
 * @return true if initialized and counters are available
 * @return false if not initialized or no counters exist
 *
 * @note Call this before attempting to start monitoring or read frequencies
 */
bool FreqMonitor::is_ready() const {
    return initialized_ && !counters_.empty();
}

/**
 * @brief Start frequency monitoring on all available counters
 *
 * Resets and enables all configured frequency counters to begin monitoring
 * GPU frequency. This function must be called before attempting to read
 * frequency values.
 *
 * @return true if all counters were successfully started
 * @return false if any counter failed to start or monitor is not ready
 */
bool FreqMonitor::start_monitoring() {
    if (!is_ready()) {
        return false;
    }

    bool success = true;

    // Reset and enable all counters
    for (auto& counter : counters_) {
        if (!reset_counter(counter) || !enable_counter(counter)) {
            PPS_LOG_ERROR("Failed to start counter %s", counter.name.c_str());
            success = false;
        }
    }

    monitoring_ = success;
    return success;
}

/**
 * @brief Stop frequency monitoring on all counters
 *
 * Disables all active frequency counters to halt monitoring.
 * This function should be called when monitoring is no longer needed
 * to free system resources.
 *
 * @return true if all counters were successfully stopped
 * @return false if any counter failed to stop
 */
bool FreqMonitor::stop_monitoring() {
    if (!monitoring_) {
        return true;
    }

    bool success = true;

    // Disable all counters
    for (auto& counter : counters_) {
        if (!disable_counter(counter)) {
            PPS_LOG_ERROR("Failed to stop counter %s", counter.name.c_str());
            success = false;
        }
    }

    monitoring_ = false;
    return success;
}

/**
 * @brief Reset all frequency counters to zero
 *
 * Resets the accumulated values of all frequency counters to zero.
 * This is useful for interval-based measurements where you want to
 * measure frequency over specific time periods.
 *
 * @return true if all counters were successfully reset
 * @return false if monitor is not ready or any counter failed to reset
 */
bool FreqMonitor::reset_counters() {
    if (!is_ready()) {
        return false;
    }

    bool success = true;
    for (auto& counter : counters_) {
        if (!reset_counter(counter)) {
            success = false;
        }
    }

    return success;
}

/**
 * @brief Read current frequency values from all counters
 *
 * Retrieves the current frequency measurements from all configured
 * GPU frequency counters. The values represent actual GPU frequencies
 * in implementation-defined units (typically MHz or raw counter values).
 *
 * @param values Output vector to store frequency values, one per GT tile
 * @return true if all counters were successfully read
 * @return false if monitor is not ready or any counter failed to read
 */
bool FreqMonitor::read_frequencies(std::vector<uint64_t>& values) {
    if (!is_ready()) {
        PPS_LOG_ERROR("FreqMonitor not ready for reading frequencies");
        return false;
    }

    values.clear();
    values.resize(counters_.size(), 0);

    bool success = true;
    size_t successful_reads = 0;
    
    for (size_t i = 0; i < counters_.size(); ++i) {
        if (!read_counter(counters_[i], values[i])) {
            PPS_LOG_ERROR("Failed to read frequency from counter %zu (GT%d): %s", 
                         i, counters_[i].gt_value, counters_[i].name.c_str());
            values[i] = 0;
            success = false;
        } else {
            successful_reads++;
            /* PPS_LOG("GT%d frequency: %lu Hz", counters_[i].gt_value, values[i]); */
        }
    }

    if (success) {
        /* PPS_LOG("Successfully read frequencies from all %zu counters", counters_.size()); */
    } else {
        PPS_LOG_ERROR("Only %zu out of %zu frequency counters read successfully", 
                     successful_reads, counters_.size());
    }

    return success;
}

/**
 * @brief Get the GT (Graphics Technology) number for a counter at given index
 *
 * Returns the GT tile number associated with the frequency counter
 * at the specified index. GT numbers typically start from 0 and
 * correspond to different GPU tiles or engines.
 *
 * @param index Counter position (0-based)
 * @return GT number (0, 1, etc.) for valid indices
 * @return -1 if index is out of bounds
 */
int FreqMonitor::get_gt_number(size_t index) const {
    if (index >= counters_.size()) {
        return -1;
    }
    return counters_[index].gt_value;
}

/**
 * @brief Get a pointer to the frequency counter at the specified index
 *
 * Provides read-only access to the FreqCounter structure containing
 * detailed information about the counter including file descriptor,
 * configuration, and associated GT number.
 *
 * @param index Counter position (0-based)
 * @return Pointer to FreqCounter structure for valid indices
 * @return nullptr if index is out of bounds
 */
const FreqCounter* FreqMonitor::get_counter(size_t index) const {
    if (index >= counters_.size()) {
        return nullptr;
    }
    return &counters_[index];
}

/**
 * @brief Discover and configure Intel Xe GPU Performance Monitoring Unit (PMU)
 *
 * Searches the Linux sysfs event_source devices directory for Intel Xe GPU
 * PMU instances. Xe PMUs typically have names like "xe_0000:00:02.0" or
 * start with "xe_". When found, reads the PMU type ID and configures
 * internal PMU information structure.
 *
 * @return true if Intel Xe PMU was found and configured
 * @return false if no Xe PMU was found or sysfs access failed
 */
bool FreqMonitor::find_xe_pmu() {
    DIR *dir = opendir(SYSFS_EVENT_SOURCE_DEVICES);
    if (!dir) {
        PPS_LOG_ERROR("Cannot open %s", SYSFS_EVENT_SOURCE_DEVICES);
        return false;
    }

    struct dirent *entry;
    bool found = false;

    while ((entry = readdir(dir)) != nullptr) {
        // Look for Intel Xe PMU devices (xe_0000:00:02.0 format)
        if (strncmp(entry->d_name, "xe_", 3) == 0 ||
            strstr(entry->d_name, "0000:00:02.0") != nullptr) {

            std::string pmu_path = std::string(SYSFS_EVENT_SOURCE_DEVICES) + "/" + std::string(entry->d_name);
            std::string type_path = pmu_path + "/type";

            int pmu_type;
            if (read_sysfs_int(type_path, pmu_type)) {
                pmu_info_.name = entry->d_name;
                pmu_info_.type = pmu_type;
                pmu_info_.events_path = pmu_path + "/events";

                PPS_LOG("Found Intel Xe PMU: %s (type=%d)", pmu_info_.name.c_str(), pmu_info_.type);

                found = true;
                break;
            }
        }
    }

    closedir(dir);
    return found;
}

/**
 * @brief Find and parse event configuration for a specific event and GT tile
 *
 * Reads the PMU event definition from sysfs and constructs the proper
 * configuration value for perf_event_open. For Intel Xe GPUs, combines
 * the base event code with GT-specific bits to target the correct GPU tile.
 *
 * @param event_name Name of the PMU event (e.g., "gt-actual-frequency")
 * @param config Output parameter for the complete event configuration value
 * @param gt_value GT tile number to monitor (0, 1, etc.)
 * @return true if event was found and configuration was successfully parsed
 * @return false if event file doesn't exist or parsing failed
 *
 * @note Constructs 64-bit config with event code in bits 0-11, GT in bits 60-63
 * @note Event files contain strings like "event=0x04" which are parsed to extract codes
 */
bool FreqMonitor::find_event_config(const std::string& event_name, uint64_t& config, int gt_value) {
    std::string event_path = pmu_info_.events_path + "/" + event_name;
    std::string config_str;

    if (!read_sysfs_string(event_path, config_str)) {
        PPS_LOG_ERROR("Could not read event file: %s", event_path.c_str());
        return false;
    }

    // Parse event=0x04 format
    const std::string event_prefix = "event=";
    size_t event_pos = config_str.find(event_prefix);
    if (event_pos == std::string::npos) {
        PPS_LOG_ERROR("Could not parse event code from: %s", config_str.c_str());
        return false;
    }

    uint64_t event_code = strtoull(config_str.c_str() + event_pos + event_prefix.length(), nullptr, 0);

    /* Construct config value: event in bits 0-11, gt in bits 60-63
     *
     * Intel Xe GPU PMU uses a 64-bit config field with specific bit layouts:
     * - Bits 0-11:  Event code (what to measure, e.g., 0x04 = frequency)
     * - Bits 60-63: GT selector (which GPU tile/engine to monitor)
     */
    config = event_code | ((uint64_t)gt_value << 60);

    PPS_LOG("Found event %s: event_code=0x%lx, gt=%d, final_config=0x%lx",
            event_name.c_str(), event_code, gt_value, config);

    return true;
}

/**
 * @brief Create a new frequency counter for the specified GT tile
 *
 * Creates a perf_event_open file descriptor for monitoring GPU frequency
 * on the specified GT tile. Tries multiple parameter combinations to
 * find a working configuration, as GPU monitoring requirements can vary
 * between systems and kernel versions.
 *
 * @param config The complete event configuration value from find_event_config()
 * @param gt_value GT tile number this counter will monitor
 * @return true if counter was successfully created and added to counters_ list
 * @return false if all perf_event_open attempts failed
 */
bool FreqMonitor::create_counter(uint64_t config, int gt_value) {
    struct perf_event_attr pe;
    memset(&pe, 0, sizeof(struct perf_event_attr));

    pe.type = pmu_info_.type;
    pe.size = sizeof(struct perf_event_attr);
    pe.config = config;
    pe.disabled = 1;
    pe.exclude_kernel = 0;  /* Don't exclude kernel for GPU events */
    pe.exclude_hv = 0;      /* Don't exclude hypervisor for GPU events */
    pe.exclude_user = 0;    /* Don't exclude user space */
    pe.read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING;

    int fd = -1;

    // Monitor current process and CPUs
    fd = perf_event_open(&pe, -1, 0, -1, 0);
    if (fd < 0) {
        PPS_LOG_ERROR("Error opening frequency event for GT%d (config=0x%lx): %s",
                     gt_value, config, strerror(errno));
        return false;
    }

    // Create and store the counter
    counters_.emplace_back();
    FreqCounter& counter = counters_.back();

    counter.fd = fd;
    counter.name = "gt-actual-frequency,gt=" + std::to_string(gt_value);
    counter.config = config;
    counter.pmu_type = pmu_info_.type;
    counter.gt_value = gt_value;

    PPS_LOG("Created counter: %s (fd=%d)", counter.name.c_str(), counter.fd);

    return true;
}

/**
 * @brief Enable a frequency counter to start collecting data
 *
 * Issues PERF_EVENT_IOC_ENABLE ioctl to the counter's file descriptor
 * to begin data collection. Counter must be enabled before readings
 * will reflect actual GPU activity.
 *
 * @param counter Reference to the FreqCounter to enable
 * @return true if ioctl succeeded
 * @return false if ioctl failed (logs error with errno details)
 */
bool FreqMonitor::enable_counter(FreqCounter& counter) {
    if (ioctl(counter.fd, PERF_EVENT_IOC_ENABLE, 0) < 0) {
        PPS_LOG_ERROR("Failed to enable counter %s: %s", counter.name.c_str(), strerror(errno));
        return false;
    }
    return true;
}

/**
 * @brief Disable a frequency counter to stop collecting data
 *
 * Issues PERF_EVENT_IOC_DISABLE ioctl to the counter's file descriptor
 * to halt data collection. Disabled counters preserve their accumulated
 * values but stop updating.
 *
 * @param counter Reference to the FreqCounter to disable
 * @return true if ioctl succeeded
 * @return false if ioctl failed (logs error with errno details)
 */
bool FreqMonitor::disable_counter(FreqCounter& counter) {
    if (ioctl(counter.fd, PERF_EVENT_IOC_DISABLE, 0) < 0) {
        PPS_LOG_ERROR("Failed to disable counter %s: %s", counter.name.c_str(), strerror(errno));
        return false;
    }
    return true;
}

/**
 * @brief Reset a frequency counter's accumulated value to zero
 *
 * Issues PERF_EVENT_IOC_RESET ioctl to clear the counter's accumulated
 * value back to zero. This is useful for interval-based measurements
 * where you want to measure activity over specific time periods.
 *
 * @param counter Reference to the FreqCounter to reset
 * @return true if ioctl succeeded
 * @return false if ioctl failed (logs error with errno details)
 */
bool FreqMonitor::reset_counter(FreqCounter& counter) {
    if (ioctl(counter.fd, PERF_EVENT_IOC_RESET, 0) < 0) {
        PPS_LOG_ERROR("Failed to reset counter %s: %s", counter.name.c_str(), strerror(errno));
        return false;
    }
    return true;
}

/**
 * @brief Read current accumulated value from a frequency counter
 *
 * Reads the current counter value along with timing metadata using
 * the configured read_format structure. The value represents GPU
 * frequency measurements accumulated since the last reset.
 *
 * @param counter Reference to the FreqCounter to read from
 * @param value Output parameter for the counter's current value
 * @return true if read succeeded and value contains valid data
 * @return false if read failed (logs error with errno details)
 */
bool FreqMonitor::read_counter(const FreqCounter& counter, uint64_t& value) {
    read_format rf;

    if (read(counter.fd, &rf, sizeof(rf)) == sizeof(rf)) {
        value = rf.value;
        return true;
    }

    PPS_LOG_ERROR("Failed to read counter %s: %s", counter.name.c_str(), strerror(errno));
    return false;
}

/**
 * @brief Read an integer value from a sysfs file
 *
 * Opens and reads a single integer value from the specified sysfs path.
 * This is commonly used to read PMU type IDs and other numeric sysfs
 * attributes in the Linux performance monitoring subsystem.
 *
 * @param path Full filesystem path to the sysfs file
 * @param value Output parameter for the integer value read
 * @return true if file was successfully opened and integer was read
 * @return false if file open failed or read operation failed
 */
bool FreqMonitor::read_sysfs_int(const std::string& path, int& value) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return false;
    }

    file >> value;
    return !file.fail();
}

/**
 * @brief Read a string value from a sysfs file
 *
 * Opens and reads a single line of text from the specified sysfs path.
 * This is commonly used to read PMU event definitions and other string-based
 * sysfs attributes in the Linux performance monitoring subsystem.
 *
 * @param path Full filesystem path to the sysfs file
 * @param value Output parameter for the string value read
 * @return true if file was successfully opened and line was read
 * @return false if file open failed or read operation failed
 */
bool FreqMonitor::read_sysfs_string(const std::string& path, std::string& value) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return false;
    }

    std::getline(file, value);

    // Remove trailing newline if present
    if (!value.empty() && value.back() == '\n') {
        value.pop_back();
    }

    return !file.fail();
}

/**
 * @brief Main monitoring loop for continuous GPU frequency tracking
 *
 * Implements a continuous frequency monitoring loop similar to 'perf stat -I 200'.
 * Initializes the monitoring system, starts counters, and then enters a loop
 * that samples GPU frequencies every 200ms until a shutdown signal is received.
 * Outputs timestamped frequency data in a tabular format.
 *
 * @param shutdown_flag Pointer to atomic boolean for graceful shutdown signaling
 * @return 0 on successful completion
 * @return 1 if initialization or startup failed
 *
 * @note Displays header with GT tile information and timestamps with nanosecond precision
 * @note Uses 200ms sampling interval to match common perf stat behavior
 * @note Monitors shutdown_flag before and after sleep to ensure responsive shutdown
 * @note Resets counters each interval for accurate per-interval measurements
 */
int FreqMonitor::run_monitor(const std::atomic<bool>* shutdown_flag) {
    PPS_LOG_IMPORTANT("PPS Frequency Monitor - Intel Xe GPU Frequency Monitoring");
    PPS_LOG_IMPORTANT("==========================================================");

    if (!init()) {
        PPS_LOG_ERROR("Failed to initialize frequency monitor");
        return 1;
    }

    if (!start_monitoring()) {
        PPS_LOG_ERROR("Failed to start frequency monitoring");
        return 1;
    }

    PPS_LOG_IMPORTANT("Monitoring started (Press Ctrl+C to exit)");
    std::cout << "# time             ";

    // Print header for each GT tile
    for (size_t i = 0; i < get_gt_count(); ++i) {
        int gt_num = get_gt_number(i);
        std::cout << "gt" << gt_num << "-freq      ";
    }
    std::cout << std::endl;

    // Monitoring loop - similar to perf stat -I 200
    std::vector<uint64_t> frequencies;
    auto start_time = std::chrono::steady_clock::now();

    while (true) {
        // Check for shutdown signal
        if (shutdown_flag && shutdown_flag->load()) {
            PPS_LOG_IMPORTANT("Shutdown requested, stopping frequency monitoring");
            break;
        }

        // Sleep for 200ms (similar to perf stat -I 200)
        std::this_thread::sleep_for(std::chrono::milliseconds(200));

        // Check again after sleep
        if (shutdown_flag && shutdown_flag->load()) {
            PPS_LOG_IMPORTANT("Shutdown requested, stopping frequency monitoring");
            break;
        }

        // Reset counters for this interval
        reset_counters();

        // Small delay to let counters accumulate
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

        // Read frequency values
        if (read_frequencies(frequencies)) {
            auto now = std::chrono::steady_clock::now();
            auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - start_time);

            // Print timestamp and frequency values
            printf("%4ld.%09ld ",
                   elapsed.count() / 1000000000,
                   elapsed.count() % 1000000000);

            for (const auto& freq : frequencies) {
                printf("%12lu ", freq);
            }
            printf("\n");

        } else {
            PPS_LOG_ERROR("Failed to read frequency values");
        }
    }

    stop_monitoring();
    return 0;
}

} // namespace pps
