cmake_minimum_required(VERSION 3.21)

project(AshanCore VERSION 0.6.3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# CommonLibSSE-NG (alandtse line, pinned to a release tag so CI links its prebuilt bundle).
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/CommonLibSSE commonlib)

add_commonlibsse_plugin(${PROJECT_NAME}
	NAME "AshanCore"
	AUTHOR "Luc"
	VERSION ${PROJECT_VERSION}
	SOURCES src/main.cpp src/MovementProbe.cpp src/MovementProbe.h src/Settings.cpp src/Settings.h src/SlideFix.cpp src/SlideFix.h src/FallDamage.cpp src/FallDamage.h src/Hull.cpp src/Hull.h src/CrouchCam.cpp src/CrouchCam.h src/Input.cpp src/Input.h src/Moves.cpp src/Moves.h src/MoveMath.h src/Autopilot.cpp src/Autopilot.h
		src/Grid.h src/Game.h src/Json.h src/UltralightApi.h src/Overlay.cpp src/Overlay.h src/UI.cpp src/UI.h src/Inventory.cpp src/Inventory.h src/Magic.cpp src/Magic.h
		src/ItemRules.cpp src/ItemRules.h src/Hud.cpp src/Hud.h src/SelfTest.cpp src/SelfTest.h src/CrashLog.cpp src/CrashLog.h
		src/CoSave.cpp src/CoSave.h src/Character.cpp src/Character.h src/Sounds.cpp src/Sounds.h)

# CommonLibSSE-NG headers are PCH-dependent.
target_precompile_headers(${PROJECT_NAME} PRIVATE src/pch.h)
target_compile_options(${PROJECT_NAME} PRIVATE /utf-8 /Zi)
target_link_options(${PROJECT_NAME} PRIVATE /DEBUG:FULL /OPT:REF /OPT:ICF)
# The UI: D3D11 shader compiler for the overlay's two tiny shaders. Ultralight itself is loaded at run time.
target_link_libraries(${PROJECT_NAME} PRIVATE d3dcompiler dbghelp ole32 xaudio2)
