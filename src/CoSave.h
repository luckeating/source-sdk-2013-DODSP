#pragma once

// The plugin's one co-save: owns the SKSE callbacks and hands each record to the module that owns its type.
namespace Ashan::CoSave
{
	void Install();  // plugin load
}
