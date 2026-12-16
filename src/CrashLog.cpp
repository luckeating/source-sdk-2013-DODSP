// A crash report of our own: when the game is about to die on an access violation (or another fatal CPU fault),
// write the faulting address and the call stack - module!function+offset, resolved with AshanCore.pdb for our
// frames - into AshanCore.log. No crash-logger mod needed to find out where a crash came from.
#include "CrashLog.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <DbgHelp.h>

#include <atomic>

#pragma comment(lib, "dbghelp.lib")

namespace Ashan::CrashLog
{
	namespace
	{
		std::atomic<int> g_reports{ 0 };
		bool             g_symInit = false;

		std::string ModuleOf(DWORD64 a_addr, DWORD64& a_base)
		{
			HMODULE mod = nullptr;
			a_base = 0;
			if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
					reinterpret_cast<LPCSTR>(a_addr), &mod) || !mod) {
				return "?";
			}
			a_base = reinterpret_cast<DWORD64>(mod);
			char path[MAX_PATH]{};
			GetModuleFileNameA(mod, path, MAX_PATH);
			const char* slash = std::strrchr(path, '\\');
			return slash ? slash + 1 : path;
		}

		std::string Describe(DWORD64 a_addr)
		{
			DWORD64     base = 0;
			std::string mod = ModuleOf(a_addr, base);
			std::string out = std::format("{:016X} {}+{:X}", a_addr, mod, a_addr - base);
			if (g_symInit) {
				alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256]{};
				auto*                     sym = reinterpret_cast<SYMBOL_INFO*>(buf);
				sym->SizeOfStruct = sizeof(SYMBOL_INFO);
				sym->MaxNameLen = 255;
				DWORD64 disp = 0;
				if (SymFromAddr(GetCurrentProcess(), a_addr, &disp, sym)) {
					out += std::format("  {}+0x{:X}", sym->Name, disp);
					IMAGEHLP_LINE64 line{ sizeof(IMAGEHLP_LINE64) };
					DWORD           ld = 0;
					if (SymGetLineFromAddr64(GetCurrentProcess(), a_addr, &ld, &line)) {
						const char* f = std::strrchr(line.FileName, '\\');
						out += std::format("  ({}:{})", f ? f + 1 : line.FileName, line.LineNumber);
					}
				}
			}
			return out;
		}

		LONG CALLBACK Handler(EXCEPTION_POINTERS* a_ep)
		{
			const auto code = a_ep->ExceptionRecord->ExceptionCode;
			const bool fatal = code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_ILLEGAL_INSTRUCTION ||
			                   code == EXCEPTION_PRIV_INSTRUCTION || code == EXCEPTION_INT_DIVIDE_BY_ZERO || code == EXCEPTION_STACK_OVERFLOW ||
			                   code == EXCEPTION_ARRAY_BOUNDS_EXCEEDED || code == EXCEPTION_BREAKPOINT ||  // WebKit's CRASH() and asserts
			                   code == EXCEPTION_NONCONTINUABLE_EXCEPTION || code == 0xC0000374;          // heap corruption
			if (!fatal || g_reports.fetch_add(1) >= 8) {
				return EXCEPTION_CONTINUE_SEARCH;
			}
			const auto rip = static_cast<DWORD64>(a_ep->ContextRecord->Rip);
			SKSE::log::critical("FAULT {:X} on thread {} at {} (if the game then closed, this is the crash)", static_cast<unsigned>(code), GetCurrentThreadId(), Describe(rip));
			if (code == EXCEPTION_ACCESS_VIOLATION && a_ep->ExceptionRecord->NumberParameters >= 2) {
				SKSE::log::critical("  {} address {:016X}", a_ep->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
					a_ep->ExceptionRecord->ExceptionInformation[1]);
			}
			if (auto log = spdlog::default_logger()) {
				log->flush();  // the first line reaches the disk even if walking the stack goes wrong
			}
			// Stack: walk a copy of the faulting context.
			CONTEXT      ctx = *a_ep->ContextRecord;
			STACKFRAME64 sf{};
			sf.AddrPC.Offset = ctx.Rip;
			sf.AddrPC.Mode = AddrModeFlat;
			sf.AddrFrame.Offset = ctx.Rbp;
			sf.AddrFrame.Mode = AddrModeFlat;
			sf.AddrStack.Offset = ctx.Rsp;
			sf.AddrStack.Mode = AddrModeFlat;
			for (int i = 0; i < 24; ++i) {
				if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), GetCurrentThread(), &sf, &ctx, nullptr, SymFunctionTableAccess64,
						SymGetModuleBase64, nullptr) ||
					sf.AddrPC.Offset == 0) {
					break;
				}
				SKSE::log::critical("  #{:02} {}", i, Describe(sf.AddrPC.Offset));
			}
			if (auto log = spdlog::default_logger()) {
				log->flush();
			}
			return EXCEPTION_CONTINUE_SEARCH;  // the game (or another crash handler) still decides what happens
		}
	}

	void Install()
	{
		// Symbols: our own pdb sits next to AshanCore.dll in Data\SKSE\Plugins.
		HMODULE self = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&Install), &self);
		char dir[MAX_PATH]{};
		GetModuleFileNameA(self, dir, MAX_PATH);
		if (char* s = std::strrchr(dir, '\\')) {
			*s = 0;
		}
		SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
		g_symInit = SymInitialize(GetCurrentProcess(), dir, TRUE) != FALSE;
		// Last in line: only faults nobody handles first reach us... except vectored handlers run first, so we filter
		// to fatal CPU faults and report at most eight (a fault some other code handles is reported too, so the last
		// one before the game closes is the crash).
		AddVectoredExceptionHandler(0, Handler);
		SKSE::log::info("crash log: on (symbols {})", g_symInit ? "loaded" : "unavailable");
	}
}
