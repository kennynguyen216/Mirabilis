#include "Core/Log.h"
#include "Core/Assert.h"
#include "HAL/PlatformMisc.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

// ponytail: stdio backend in place of FirstPrinciples' spdlog one. Every line is written
// synchronously under one lock; buffer verbose lines if logging ever shows up in a profile.
namespace FP::Log
{
	namespace
	{
		struct Sink
		{
			SinkFn Fn = nullptr;
			void* UserData = nullptr;
		};

		struct LogState
		{
			std::mutex Mutex;
			std::atomic<LogLevel> MinimumLevel{ LogLevel::Info };
			Sink Sinks[8];
			std::FILE* File = nullptr;
			// Dispatches currently calling sinks (guarded by Mutex); RemoveSink waits for zero.
			int InFlight = 0;
			std::condition_variable Idle;

			~LogState()
			{
				if (File)
					std::fclose(File);
			}
		};

		LogState& GetState()
		{
			static LogState state;
			return state;
		}

		// How many sink dispatches this thread is inside (a sink may log, which nests).
		thread_local int t_DispatchDepth = 0;

		const char* LevelName(LogLevel level)
		{
			switch (level)
			{
			case LogLevel::Verbose: return "verbose";
			case LogLevel::Info: return "info";
			case LogLevel::Warning: return "warning";
			case LogLevel::Error: return "error";
			}
			return "info";
		}

		std::tm LocalTime(std::time_t time)
		{
			std::tm local{};
#if FP_PLATFORM_WINDOWS
			localtime_s(&local, &time);
#else
			localtime_r(&time, &local);
#endif
			return local;
		}

		// Moves name.log to name.1.log, name.1.log to name.2.log and so on, keeping three.
		void RotateRuns(const std::filesystem::path& path)
		{
			std::error_code ec;
			const std::filesystem::path stem = path.parent_path() / path.stem();
			const std::string extension = path.extension().string();
			const auto numbered = [&](int n) { return std::filesystem::path(stem.string() + "." + std::to_string(n) + extension); };
			std::filesystem::remove(numbered(3), ec);
			for (int n = 2; n >= 1; --n)
				std::filesystem::rename(numbered(n), numbered(n + 1), ec);
			std::filesystem::rename(path, numbered(1), ec);
		}
	}

	void WriteV(LogLevel level, const char* fmt, va_list args)
	{
		LogState& state = GetState();
		if (level < state.MinimumLevel.load(std::memory_order_relaxed))
			return;

		// Most lines fit the stack buffer. Longer ones are formatted again at full size.
		char buffer[1024];
		va_list copy;
		va_copy(copy, args);
		const int length = std::vsnprintf(buffer, sizeof(buffer), fmt, args);
		if (length < 0)
		{
			va_end(copy);
			return;
		}
		std::string text;
		const char* message = buffer;
		if (length >= static_cast<int>(sizeof(buffer)))
		{
			text.resize(static_cast<usize>(length) + 1);
			std::vsnprintf(text.data(), text.size(), fmt, copy);
			message = text.c_str();
		}
		va_end(copy);

		const auto now = std::chrono::system_clock::now();
		const std::tm local = LocalTime(std::chrono::system_clock::to_time_t(now));
		const int millis = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
		char stamp[32];
		std::snprintf(stamp, sizeof(stamp), "%02d:%02d:%02d.%03d", local.tm_hour, local.tm_min, local.tm_sec, millis);

		std::string line = std::string("[") + stamp + "] [" + LevelName(level) + "] " + message;

		// Sinks run after the lock is released: one that logs or adds a sink would otherwise
		// deadlock on this non-recursive mutex. Sinks removed meanwhile may still get this one line.
		Sink sinks[8];
		{
			std::lock_guard lock(state.Mutex);
			std::FILE* console = level >= LogLevel::Warning ? stderr : stdout;
			std::fprintf(console, "%s\n", line.c_str());
			PlatformMisc::DebugOutput(line.c_str());
			if (state.File)
			{
				const auto thread = std::hash<std::thread::id>()(std::this_thread::get_id());
				std::fprintf(state.File, "[%04d-%02d-%02d %s] [%zx] [%s] %s\n", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
					stamp, thread, LevelName(level), message);
				// A crash would lose whatever is still in the stdio buffer, and these are the lines
				// that explain it. Info and verbose lines wait for the buffer to fill.
				if (level >= LogLevel::Warning)
					std::fflush(state.File);
			}
			std::copy(std::begin(state.Sinks), std::end(state.Sinks), sinks);
			++state.InFlight;
		}
		++t_DispatchDepth;
		for (const Sink& sink : sinks)
		{
			if (sink.Fn)
				sink.Fn(level, line.c_str(), sink.UserData);
		}
		--t_DispatchDepth;
		{
			std::lock_guard lock(state.Mutex);
			if (--state.InFlight == 0)
				state.Idle.notify_all();
		}
	}

	void Write(LogLevel level, const char* fmt, ...)
	{
		va_list args;
		va_start(args, fmt);
		WriteV(level, fmt, args);
		va_end(args);
	}

	void AddSink(SinkFn fn, void* userData)
	{
		LogState& state = GetState();
		std::lock_guard lock(state.Mutex);
		for (Sink& sink : state.Sinks)
		{
			if (!sink.Fn)
			{
				sink = { fn, userData };
				return;
			}
		}
	}

	void RemoveSink(SinkFn fn, void* userData)
	{
		LogState& state = GetState();
		std::unique_lock lock(state.Mutex);
		for (Sink& sink : state.Sinks)
		{
			if (sink.Fn == fn && sink.UserData == userData)
				sink = {};
		}
		// A dispatch that copied the sink before it was cleared may still be calling it. Wait for
		// all of them, except when we are inside a sink ourselves (waiting would deadlock on our own call).
		// ponytail: waits for every dispatch, not just ones holding this sink; fine unless logging never pauses.
		if (t_DispatchDepth == 0)
			state.Idle.wait(lock, [&state]() { return state.InFlight == 0; });
	}

	void SetMinimumLevel(LogLevel level)
	{
		GetState().MinimumLevel.store(level, std::memory_order_relaxed);
	}

	bool OpenFile(const char* path)
	{
		const std::filesystem::path file(path);
		std::error_code ec;
		if (file.has_parent_path())
			std::filesystem::create_directories(file.parent_path(), ec);

		LogState& state = GetState();
		bool opened = false;
		{
			// Windows cannot rename a file that is still open, so close the current one first.
			std::lock_guard lock(state.Mutex);
			if (state.File)
				std::fclose(state.File);
			RotateRuns(file);
			state.File = std::fopen(path, "w");
			opened = state.File != nullptr;
		}
		if (!opened)
		{
			Write(LogLevel::Error, "Could not open log file %s", path);
			return false;
		}
		Write(LogLevel::Verbose, "Logging to %s", path);
		return true;
	}

	void Flush()
	{
		LogState& state = GetState();
		std::lock_guard lock(state.Mutex);
		std::fflush(stdout);
		std::fflush(stderr);
		if (state.File)
			std::fflush(state.File);
	}
}

namespace FP::Detail
{
	bool ReportAssertFailure(const char* expr, const char* file, int line, const char* fmt, ...)
	{
		char message[1024] = {};
		if (fmt)
		{
			va_list args;
			va_start(args, fmt);
			std::vsnprintf(message, sizeof(message), fmt, args);
			va_end(args);
		}
		Log::Write(LogLevel::Error, "Assertion failed: %s %s\n  at %s:%d", expr, message, file, line);
		Log::Flush();
		return PlatformMisc::IsDebuggerPresent();
	}

	void FatalError(const char* file, int line, const char* fmt, ...)
	{
		char message[1024];
		va_list args;
		va_start(args, fmt);
		std::vsnprintf(message, sizeof(message), fmt, args);
		va_end(args);
		Log::Write(LogLevel::Error, "Fatal error: %s\n  at %s:%d", message, file, line);
		Log::Flush();
		if (PlatformMisc::IsDebuggerPresent())
			FP_DEBUGBREAK();
		std::abort();
	}
}
