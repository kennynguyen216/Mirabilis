#include <doctest/doctest.h>
#include "Core/Log.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

using namespace FP;

namespace
{
	std::string ReadAll(const std::filesystem::path& path)
	{
		std::ifstream file(path);
		std::stringstream text;
		text << file.rdbuf();
		return text.str();
	}

	void CollectLine(LogLevel, const char* message, void* userData)
	{
		static_cast<std::string*>(userData)->append(message).append("\n");
	}
}

TEST_CASE("Log_SinksSeeLinesAtOrAboveTheMinimumLevel")
{
	std::string seen;
	Log::AddSink(&CollectLine, &seen);
	Log::SetMinimumLevel(LogLevel::Warning);
	FP_LOG("hidden line");
	FP_LOG_WARN("shown %d", 42);
	Log::SetMinimumLevel(LogLevel::Info);
	Log::RemoveSink(&CollectLine, &seen);
	FP_LOG_ERROR("after removal");

	CHECK(seen.find("hidden line") == std::string::npos);
	CHECK(seen.find("[warning] shown 42") != std::string::npos);
	CHECK(seen.find("after removal") == std::string::npos);
}

TEST_CASE("Log_OpenFileKeepsTheLastThreeRuns")
{
	const std::filesystem::path dir = std::filesystem::temp_directory_path() / "mirabilis-log-test";
	std::filesystem::remove_all(dir);
	const std::string path = (dir / "run.log").string();

	for (int run = 1; run <= 5; ++run)
	{
		REQUIRE(Log::OpenFile(path.c_str()));
		FP_LOG("run %d", run);
		Log::Flush();
	}

	CHECK(ReadAll(dir / "run.log").find("run 5") != std::string::npos);
	CHECK(ReadAll(dir / "run.1.log").find("run 4") != std::string::npos);
	CHECK(ReadAll(dir / "run.3.log").find("run 2") != std::string::npos);
	CHECK_FALSE(std::filesystem::exists(dir / "run.4.log"));

	// Leave the log on a file outside the test folder so the folder can be removed.
	REQUIRE(Log::OpenFile((std::filesystem::temp_directory_path() / "mirabilis-log-test-final.log").string().c_str()));
	std::filesystem::remove_all(dir);
}

TEST_CASE("Log_WarningsAndErrorsReachTheFileWithoutAFlush")
{
	const std::filesystem::path path = std::filesystem::temp_directory_path() / "mirabilis-log-test-flush.log";
	REQUIRE(Log::OpenFile(path.string().c_str()));
	FP_LOG_WARN("flush check warning");
	FP_LOG_ERROR("flush check error");

	// No Log::Flush here: a crash right now would not get one either.
	const std::string text = ReadAll(path);
	CHECK(text.find("flush check warning") != std::string::npos);
	CHECK(text.find("flush check error") != std::string::npos);

	REQUIRE(Log::OpenFile((std::filesystem::temp_directory_path() / "mirabilis-log-test-final.log").string().c_str()));
}

namespace
{
	std::atomic<bool> g_InSink{ false };

	void LoggingSink(LogLevel, const char*, void*)
	{
		// Logs once from another thread and waits for it. If the sink runs under the log lock,
		// that thread can never take the lock and the join never returns. The flag stops the
		// sink from calling itself forever.
		if (g_InSink.exchange(true))
			return;
		std::thread other([]() { FP_LOG("logged from a thread started by a sink"); });
		other.join();
		g_InSink = false;
	}
}

TEST_CASE("Log_SinkMayLogWithoutDeadlock")
{
	// With sinks called under the log mutex, the thread the sink waits for cannot log and this hangs.
	auto done = std::async(std::launch::async, []() {
		Log::AddSink(&LoggingSink, nullptr);
		FP_LOG("outer line");
		Log::RemoveSink(&LoggingSink, nullptr);
	});
	if (done.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
	{
		std::fprintf(stderr, "Log_SinkMayLogWithoutDeadlock hung: sink ran under the log lock\n");
		std::_Exit(1);
	}
}

namespace
{
	std::atomic<bool> g_SlowSinkEntered{ false };
	std::atomic<bool> g_SlowSinkRunning{ false };

	void SlowSink(LogLevel, const char*, void*)
	{
		g_SlowSinkRunning = true;
		g_SlowSinkEntered = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		g_SlowSinkRunning = false;
	}
}

TEST_CASE("Log_RemoveSinkWaitsForARunningSink")
{
	g_SlowSinkEntered = false;
	g_SlowSinkRunning = false;
	Log::AddSink(&SlowSink, nullptr);
	std::thread logger([]() { FP_LOG("slow sink line"); });
	while (!g_SlowSinkEntered)
		std::this_thread::yield();
	Log::RemoveSink(&SlowSink, nullptr);
	// If RemoveSink returned early the sink would still be sleeping here.
	CHECK(!g_SlowSinkRunning);
	logger.join();
}

namespace
{
	void SelfRemovingSink(LogLevel, const char*, void*)
	{
		Log::RemoveSink(&SelfRemovingSink, nullptr);
	}
}

TEST_CASE("Log_SinkMayRemoveItself")
{
	auto done = std::async(std::launch::async, []() {
		Log::AddSink(&SelfRemovingSink, nullptr);
		FP_LOG("remove me");
	});
	if (done.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
	{
		std::fprintf(stderr, "Log_SinkMayRemoveItself hung\n");
		std::_Exit(1);
	}
}
