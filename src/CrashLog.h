#pragma once

// Fatal CPU faults (access violations and the like) are written to AshanCore.log with the call stack, our frames
// resolved to function and line through AshanCore.pdb. Installed first thing at plugin load.
namespace Ashan::CrashLog
{
	void Install();
}
