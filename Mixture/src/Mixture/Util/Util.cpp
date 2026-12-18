#include "mxpch.hpp"
#include "Mixture/Util/Util.hpp"

#if defined(__APPLE__)
#include <mach/mach.h>
#elif defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#elif defined(__linux__)
#include <unistd.h>
#include <fstream>
#endif

namespace Mixture::Util
{
    std::optional<float> ResidentMemoryMB()
    {
#if defined(__APPLE__)
        struct mach_task_basic_info info{};
        mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
        if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
        {
            return static_cast<float>(info.resident_size) / (1024.0f * 1024.0f);
        }
#elif defined(_WIN32)
        PROCESS_MEMORY_COUNTERS pmc{};
        if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        {
            return static_cast<float>(pmc.WorkingSetSize) / (1024.0f * 1024.0f);
        }
#elif defined(__linux__)
        long pages = 0;
        std::ifstream statm("/proc/self/statm");
        if (statm >> pages >> pages)
        {
            const long pageSize = sysconf(_SC_PAGESIZE);
            if (pageSize <= 0 || pages < 0) return std::nullopt;
            return static_cast<float>(pages) * static_cast<float>(pageSize) / (1024.0f * 1024.0f);
        }
#endif
        return std::nullopt;
    }

    bool Contains(const std::string& str, const std::string& substr)
    {
        return str.find(substr) != std::string::npos;
    }

    std::string ReadFile(const std::filesystem::path& filepath)
    {
        std::string result;

        if (std::ifstream in(filepath, std::ios::in | std::ios::binary); in)
        {
            in.seekg(0, std::ios::end);

            if (const size_t size = in.tellg(); std::cmp_not_equal(size, -1))
            {
                result.resize(size);
                in.seekg(0, std::ios::beg);
                in.read(result.data(), static_cast<std::streamsize>(size));
            }
            else OPAL_ERROR("Core", "Mixture::Util::ReadFile() - Could not read from file '{0}'", filepath.string().c_str());

        }
        else OPAL_ERROR("Core", "Mixture::Util::ReadFile() - Could not open file '{0}'", filepath.string().c_str());

        return result;
    }
}
