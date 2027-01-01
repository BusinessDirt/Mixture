#include "mxpch.hpp"
#include "Mixture/Scripting/ScriptRuntime.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <future>
#include <sstream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <signal.h>
#include <cerrno>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <crt_externs.h>
#endif
#endif

namespace Mixture
{
	namespace
	{
		std::filesystem::path HostPath()
		{
#ifdef _WIN32
			std::wstring path(32768, L'\0');
			auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
			if (!count || count == path.size())
				return {};
			path.resize(count);
			return std::filesystem::path(path).parent_path() / "Managed/ScriptHost.exe";
#else
			std::error_code error;
#ifdef __APPLE__
			uint32_t size = 0;
			_NSGetExecutablePath(nullptr, &size);
			std::string path(size, '\0');
			if (_NSGetExecutablePath(path.data(), &size))
				return {};
			auto folder = std::filesystem::canonical(path.c_str(), error).parent_path();
			if (folder.filename() == "MacOS" && folder.parent_path().filename() == "Contents")
				folder = folder.parent_path().parent_path().parent_path();
#else
			auto folder = std::filesystem::read_symlink("/proc/self/exe", error).parent_path();
#endif
			if (error)
				return {};
			return folder / "Managed/ScriptHost";
#endif
		}
	} // namespace

	// Each candidate owns its process. A blocked callback can be terminated without
	// interrupting another entity or unloading code from the engine's address space.
	struct ScriptRuntime::Instance
	{
		uint64_t Generation = 0;
		bool Created = false;
#ifdef _WIN32
		HANDLE Process = nullptr, Input = nullptr, Output = nullptr;

		bool Launch(const std::filesystem::path& path)
		{
			SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
			STARTUPINFOW info{};
			info.cb = sizeof(info);
			info.dwFlags = STARTF_USESTDHANDLES;
			PROCESS_INFORMATION child{};
			bool started = CreatePipe(&info.hStdInput, &Input, &security, 0) &&
						   SetHandleInformation(Input, HANDLE_FLAG_INHERIT, 0) &&
						   CreatePipe(&Output, &info.hStdOutput, &security, 0) &&
						   SetHandleInformation(Output, HANDLE_FLAG_INHERIT, 0) &&
						   CreateProcessW(path.c_str(), nullptr, nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &info, &child);
			if (info.hStdInput)
				CloseHandle(info.hStdInput);
			if (info.hStdOutput)
				CloseHandle(info.hStdOutput);
			if (!started)
				return false;
			CloseHandle(child.hThread);
			Process = child.hProcess;
			return true;
		}
#else
		pid_t Process = -1;
		int Channel = -1;

		bool Launch(const std::filesystem::path& path)
		{
			int sockets[2];
			if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets))
				return false;
			Channel = sockets[0];
			posix_spawn_file_actions_t actions;
			if (posix_spawn_file_actions_init(&actions))
			{
				close(sockets[1]);
				return false;
			}
			auto name = path.string();
			char* args[] = {name.data(), nullptr};
#ifdef __APPLE__
			auto env = *_NSGetEnviron();
			int enabled = 1;
			bool ready = setsockopt(Channel, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) == 0;
#else
			auto env = environ;
			bool ready = true;
#endif
			pid_t child = -1;
			bool started = ready && fcntl(Channel, F_SETFD, FD_CLOEXEC) == 0 &&
						   posix_spawn_file_actions_adddup2(&actions, sockets[1], STDIN_FILENO) == 0 &&
						   posix_spawn_file_actions_adddup2(&actions, sockets[1], STDOUT_FILENO) == 0 &&
						   posix_spawn_file_actions_addclose(&actions, sockets[1]) == 0 &&
						   posix_spawn(&child, path.c_str(), &actions, nullptr, args, env) == 0;
			posix_spawn_file_actions_destroy(&actions);
			close(sockets[1]);
			if (started)
				Process = child;
			return started;
		}
#endif

		auto Request(std::string line, int milliseconds) -> std::expected<std::string, std::string>
		{
			line += '\n';
			auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
			size_t sent = 0;
			std::string response;
			while (std::chrono::steady_clock::now() < deadline && response.size() < 4096)
			{
				char buffer[1024];
#ifdef _WIN32
				DWORD count = 0;
				if (sent < line.size())
				{
					if (!WriteFile(Input, line.data() + sent, static_cast<DWORD>(line.size() - sent), &count, nullptr) || !count)
						break;
					sent += count;
					continue;
				}
				DWORD available = 0;
				if (!PeekNamedPipe(Output, nullptr, 0, nullptr, &available, nullptr))
					break;
				if (!available)
				{
					std::this_thread::yield();
					continue;
				}
				if (!ReadFile(Output, buffer, sizeof(buffer), &count, nullptr) || !count)
					break;
#else
				bool writing = sent < line.size();
				pollfd descriptor{Channel, static_cast<short>(writing ? POLLOUT : POLLIN), 0};
				auto status = poll(&descriptor, 1, 50);
				if (status == 0 || (status < 0 && errno == EINTR))
					continue;
				if (status < 0)
					break;
				if (writing)
				{
					int flags = MSG_DONTWAIT;
#ifndef __APPLE__
					flags |= MSG_NOSIGNAL;
#endif
					auto bytes = send(Channel, line.data() + sent, line.size() - sent, flags);
					if (bytes < 0 && (errno == EINTR || errno == EAGAIN))
						continue;
					if (bytes <= 0)
						break;
					sent += static_cast<size_t>(bytes);
					continue;
				}
				auto count = recv(Channel, buffer, sizeof(buffer), 0);
				if (count < 0 && errno == EINTR)
					continue;
				if (count <= 0)
					break;
#endif
				response.append(buffer, static_cast<size_t>(count));
				if (response.back() != '\n')
					continue;
				response.pop_back();
				if (response.ends_with('\r'))
					response.pop_back();
				if (response == "OK" || response.starts_with("OK "))
					return response;
				return std::unexpected(response);
			}
			return std::unexpected("C# host stopped responding or exited. Check .NET 10 and script callbacks.");
		}

		static void AppendHex(std::string& request, std::string_view bytes)
		{
			constexpr std::string_view digits = "0123456789ABCDEF";
			for (unsigned char c : bytes)
			{
				request += digits[c >> 4];
				request += digits[c & 15];
			}
		}

		auto Compile(std::string_view source, bool prepare = false) -> std::expected<void, std::string>
		{
			if (source.empty() || source.size() > 65536)
				return std::unexpected("Source empty or over script budget");
			std::string request = prepare ? "prepare" : "check";
			request += '\n';
			AppendHex(request, source);
			auto path = HostPath();
			if (path.empty() || !Launch(path))
				return std::unexpected("Cannot start Managed/ScriptHost. Rebuild with the .NET 10 SDK.");
			auto reply = Request(std::move(request), 15000);
			if (!reply)
				return std::unexpected(reply.error());
			return {};
		}

		auto Activate(Entity& entity) -> std::expected<void, std::string>
		{
			if (!entity.HasComponent<TransformComponent>())
				return std::unexpected("Missing player transform");
			const auto& pos = entity.GetComponent<TransformComponent>().Position;
			auto request = std::format("start {} {} {} {}", static_cast<uint64_t>(entity.GetUUID()), pos.x, pos.y, pos.z);
			if (entity.HasComponent<MeshRendererComponent>())
			{
				const auto& parameters = entity.GetComponent<MeshRendererComponent>().ScriptParameters;
				if (parameters.size() > 32)
					return std::unexpected("Too many script parameters");
				for (const auto& [key, value] : parameters)
				{
					if (key.empty() || key.size() > 64 || !std::isfinite(value))
						return std::unexpected("Invalid script parameter");
					request += ' ';
					AppendHex(request, key);
					request += std::format(" {}", value);
				}
			}

			auto reply = Request(std::move(request), 1500);
			if (!reply)
				return std::unexpected(reply.error());
			Created = true;
			return {};
		}

		~Instance()
		{
			if (Created && !Request("stop", 500))
				OPAL_WARN("Script", "C# shutdown failed");
#ifdef _WIN32
			if (Input)
				CloseHandle(Input);
			if (Output)
				CloseHandle(Output);
			if (Process)
			{
				if (WaitForSingleObject(Process, 200) == WAIT_TIMEOUT)
					TerminateProcess(Process, 1);
				CloseHandle(Process);
			}
#else
			if (Channel >= 0)
				close(Channel);
			if (Process > 0)
			{
				int status = 0;
				for (int i = 0; i < 100; ++i)
				{
					auto result = waitpid(Process, &status, WNOHANG);
					if (result == Process || (result < 0 && errno != EINTR))
						return;
					std::this_thread::sleep_for(std::chrono::milliseconds(2));
				}
				kill(Process, SIGKILL);
				while (waitpid(Process, &status, 0) < 0 && errno == EINTR)
				{
				}
			}
#endif
		}
	};

	struct ScriptRuntime::Pending
	{
		uint64_t Revision = 0, Generation = 0;
		std::future<std::expected<std::unique_ptr<Instance>, std::string>> Compilation;
	};

	ScriptRuntime::ScriptRuntime(Ref<Scene> scene, bool trusted) : m_Scene(std::move(scene)), m_Trusted(trusted) {}

	ScriptRuntime::~ScriptRuntime() = default;

	auto ScriptRuntime::Validate(std::string_view source) -> std::expected<void, std::string>
	{
		Instance check;
		return check.Compile(source);
	}

	auto ScriptRuntime::Start(UUID id, std::string_view source) -> std::expected<void, std::string>
	{
		if (Active(id))
			return std::unexpected("Already started");
		return Reload(id, source);
	}

	auto ScriptRuntime::Reload(UUID id, std::string_view source) -> std::expected<void, std::string>
	{
		m_Pending.erase(id);
		auto result = PollReload(id, 0, source, true);
		if (!result)
			return std::unexpected(result.error());
		return {};
	}

	auto ScriptRuntime::PollReload(UUID id, uint64_t revision, std::string_view source, bool wait) -> std::expected<bool, std::string>
	{
		if (!m_Trusted || !m_Scene)
			return std::unexpected("Script execution denied");
		auto entity = m_Scene->GetEntityByUUID(id);
		if (!entity.IsValid())
		{
			m_Pending.erase(id);
			return std::unexpected("Missing entity");
		}
		try
		{
			auto& job = m_Pending[id];
			if (job && job->Generation != entity.GetID())
			{
				m_Pending.erase(id);
				return std::unexpected("Stale script entity");
			}
			// Drain a superseded compilation before launching another. Only one worker per player.
			if (job && job->Revision != revision)
			{
				if (!wait && job->Compilation.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
					return false;
				job.reset();
			}
			if (!job)
			{
				if (source.empty() || source.size() > 65536)
				{
					m_Pending.erase(id);
					return std::unexpected("Source empty or over script budget");
				}
				job = std::make_unique<Pending>();
				job->Revision = revision;
				job->Generation = entity.GetID();
				job->Compilation = std::async(std::launch::async, [text = std::string(source)]() -> std::expected<std::unique_ptr<Instance>, std::string>
											  {
auto candidate=std::make_unique<Instance>();
auto compiled=candidate->Compile(text,true);
if(!compiled)return std::unexpected(compiled.error());
return candidate; });
				if (!wait)
					return false;
			}
			if (!wait && job->Compilation.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
				return false;
			auto candidate = job->Compilation.get();
			m_Pending.erase(id);
			if (!candidate)
				return std::unexpected(candidate.error());
			(*candidate)->Generation = entity.GetID();
			auto result = (*candidate)->Activate(entity);
			if (!result)
				return std::unexpected(result.error());
			m_Instances.insert_or_assign(id, std::move(*candidate));
			return true;
		}
		catch (const std::exception& error)
		{
			m_Pending.erase(id);
			return std::unexpected(error.what());
		}
	}

	auto ScriptRuntime::Update(UUID id, float dt, ActionState actions, float speed) -> std::expected<bool, std::string>
	{
		auto it = m_Instances.find(id);
		if (it == m_Instances.end())
			return std::unexpected("No running script");
		auto& instance = *it->second;
		auto entity = m_Scene->GetEntityByUUID(id);
		auto fail = [&](std::string error) -> std::expected<bool, std::string>
		{Destroy(id);return std::unexpected(std::move(error)); };
		if (!entity.IsValid() || entity.GetID() != instance.Generation || !entity.HasComponent<TransformComponent>())
			return fail("Stale script entity");
		const auto& pos = entity.GetComponent<TransformComponent>().Position;
		auto reply = instance.Request(std::format("{} {} {} {} {} {} {} {}", dt, actions.MoveX, actions.MoveY, actions.TriggerPressed ? 1 : 0, speed, pos.x, pos.y, pos.z), 1000);
		if (!reply)
			return fail(reply.error());
		std::istringstream fields(*reply);
		fields.imbue(std::locale::classic());
		std::string tag;
		double dx = 0, dy = 0;
		int click = 0;
		if (!(fields >> tag >> dx >> dy >> click) || tag != "OK" || (click != 0 && click != 1))
			return fail("Invalid C# movement response");
		auto& pose = entity.GetComponent<TransformComponent>();
		const double x = pose.Position.x + dx, y = pose.Position.y + dy;
		if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1e7 || std::abs(y) > 1e7)
			return fail("Invalid movement");
		pose.Position.x = static_cast<float>(x);
		pose.Position.y = static_cast<float>(y);
		return click != 0;
	}

	void ScriptRuntime::Destroy(UUID id)
	{
		m_Pending.erase(id);
		m_Instances.erase(id);
	}
} // namespace Mixture
