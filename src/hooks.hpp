#pragma once
namespace dsc::hooks {
// Game thread, from mod_initialize. The loader removes the hooks on unload.
bool install();
// Game thread, from mod_shutdown: releases anything the hooks left pressed.
void shutdown();
}
