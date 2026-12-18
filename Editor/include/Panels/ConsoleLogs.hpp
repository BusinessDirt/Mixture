#pragma once

#include "Opal/Log.hpp"
#include <spdlog/sinks/callback_sink.h>
#include <spdlog/details/os.h>
#include <deque>
#include <mutex>
#include <string>
#include <ctime>

namespace Mixture
{
    enum class LogLevel
    {
        Info,
        Warning,
        Error
    };

    struct LogMessage
    {
        LogLevel Level = LogLevel::Info;
        std::string Message;
        std::string Timestamp;

        bool Matches(bool info, bool warnings, bool errors, std::string_view filter) const
        {
            const bool enabled = Level == LogLevel::Info ? info : Level == LogLevel::Warning ? warnings : errors;
            return enabled && Message.find(filter) != std::string::npos;
        }
    };

    /** Receives worker logs while attached. Snapshot releases the lock before UI work. */
    class ConsoleLogs
    {
    public:
        static constexpr size_t Capacity = 1024;

        ConsoleLogs() = default;
        ConsoleLogs(const ConsoleLogs&) = delete;
        ConsoleLogs& operator=(const ConsoleLogs&) = delete;
        ~ConsoleLogs() { Detach(); }

        void Attach()
        {
            if (m_Sink) return;
            m_Sink = std::make_shared<spdlog::sinks::callback_sink_mt>([this](const spdlog::details::log_msg& msg)
            {
                const auto level = msg.level >= spdlog::level::err ? LogLevel::Error
                    : msg.level == spdlog::level::warn ? LogLevel::Warning : LogLevel::Info;
                Add(level, std::string_view(msg.payload.data(), msg.payload.size()));
            });
            Opal::LogRegistry::Get().AddObserver(m_Sink);
        }

        void Detach()
        {
            if (m_Sink) Opal::LogRegistry::Get().RemoveObserver(m_Sink);
            m_Sink.reset();
        }

        void Add(LogLevel level, std::string_view message)
        {
            const auto time = spdlog::details::os::localtime();
            char stamp[16]{};
            std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &time);
            std::lock_guard lock(m_Mutex);
            if (m_Logs.size() == Capacity) m_Logs.pop_front();
            m_Logs.push_back({ level, std::string(message.substr(0, 4096)), stamp });
        }

        void Clear()
        {
            std::lock_guard lock(m_Mutex);
            m_Logs.clear();
        }

        std::deque<LogMessage> Snapshot() const
        {
            std::lock_guard lock(m_Mutex);
            return m_Logs;
        }

    private:
        spdlog::sink_ptr m_Sink;
        mutable std::mutex m_Mutex;
        std::deque<LogMessage> m_Logs;
    };
}
