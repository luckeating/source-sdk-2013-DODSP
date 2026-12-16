#pragma once

// The slice of Ultralight 1.3's C API (and the JavaScriptCore C API it exports) that the overlay uses.
// Declared here from the 1.3.0 headers (Ultralight-API commit c78adf6, the SDK in "Modding Tools\Ultralight-sdk-
// latest-win-x64", Ultralight 1.3.0 / 2023-07-19) and loaded with GetProcAddress at run time:
//  - the build needs nothing from the SDK (no headers, no import libs),
//  - a missing or wrong DLL turns the UI off with a log line instead of stopping the game from starting.
// Ultralight's own handles are opaque pointers; the enums below are the 1.3 values.
#include <cstddef>
#include <cstdint>

namespace Ashan::UL
{
	using Handle = struct ULOpaque*;
	using ULConfig = Handle;
	using ULRenderer = Handle;
	using ULView = Handle;
	using ULViewConfig = Handle;
	using ULSession = Handle;
	using ULString = Handle;
	using ULSurface = Handle;
	using ULMouseEvent = Handle;
	using ULScrollEvent = Handle;
	using ULKeyEvent = Handle;

	using JSContextRef = const struct OpaqueJSContext*;
	using JSStringRef = struct OpaqueJSString*;
	using JSObjectRef = struct OpaqueJSValue*;
	using JSValueRef = const struct OpaqueJSValue*;
	using JSObjectCallAsFunctionCallback = JSValueRef (*)(JSContextRef, JSObjectRef, JSObjectRef, std::size_t, const JSValueRef[], JSValueRef*);

	struct ULIntRect
	{
		int left, top, right, bottom;
	};

	enum ULMouseEventType : int
	{
		kMouseEventType_MouseMoved = 0,
		kMouseEventType_MouseDown = 1,
		kMouseEventType_MouseUp = 2,
	};
	enum ULMouseButton : int
	{
		kMouseButton_None = 0,
		kMouseButton_Left = 1,
		kMouseButton_Middle = 2,
		kMouseButton_Right = 3,
	};
	enum ULScrollEventType : int
	{
		kScrollEventType_ScrollByPixel = 0,
		kScrollEventType_ScrollByPage = 1,
	};
	enum ULMessageLevel : int
	{
		kMessageLevel_Log = 0,
		kMessageLevel_Warning,
		kMessageLevel_Error,
		kMessageLevel_Debug,
		kMessageLevel_Info,
	};

	using ULDOMReadyCallback = void (*)(void* user, ULView caller, unsigned long long frameId, bool isMainFrame, ULString url);
	using ULAddConsoleMessageCallback = void (*)(void* user, ULView caller, int source, int level, ULString message, unsigned int line,
		unsigned int column, ULString sourceId);
	using ULFailLoadingCallback = void (*)(void* user, ULView caller, unsigned long long frameId, bool isMainFrame, ULString url,
		ULString description, ULString errorDomain, int errorCode);

	// One pointer per function; Load() fills them all or reports the first missing one.
	struct Api
	{
		// AppCore
		void (*ulEnablePlatformFontLoader)();
		void (*ulEnablePlatformFileSystem)(ULString baseDir);
		void (*ulEnableDefaultLogger)(ULString logPath);
		// Ultralight
		const char* (*ulVersionString)();
		ULString (*ulCreateString)(const char*);
		void (*ulDestroyString)(ULString);
		char* (*ulStringGetData)(ULString);
		std::size_t (*ulStringGetLength)(ULString);
		ULConfig (*ulCreateConfig)();
		void (*ulDestroyConfig)(ULConfig);
		void (*ulConfigSetResourcePathPrefix)(ULConfig, ULString);
		void (*ulConfigSetCachePath)(ULConfig, ULString);
		void (*ulConfigSetAnimationTimerDelay)(ULConfig, double);
		ULRenderer (*ulCreateRenderer)(ULConfig);
		void (*ulDestroyRenderer)(ULRenderer);
		void (*ulUpdate)(ULRenderer);
		void (*ulRender)(ULRenderer);
		ULViewConfig (*ulCreateViewConfig)();
		void (*ulDestroyViewConfig)(ULViewConfig);
		void (*ulViewConfigSetIsAccelerated)(ULViewConfig, bool);
		void (*ulViewConfigSetIsTransparent)(ULViewConfig, bool);
		void (*ulViewConfigSetInitialDeviceScale)(ULViewConfig, double);
		void (*ulViewConfigSetInitialFocus)(ULViewConfig, bool);
		ULView (*ulCreateView)(ULRenderer, unsigned int w, unsigned int h, ULViewConfig, ULSession);
		void (*ulDestroyView)(ULView);
		void (*ulViewLoadURL)(ULView, ULString);
		ULSurface (*ulViewGetSurface)(ULView);
		JSContextRef (*ulViewLockJSContext)(ULView);
		void (*ulViewUnlockJSContext)(ULView);
		ULString (*ulViewEvaluateScript)(ULView, ULString js, ULString* exception);
		void (*ulViewFocus)(ULView);
		void (*ulViewFireMouseEvent)(ULView, ULMouseEvent);
		void (*ulViewFireScrollEvent)(ULView, ULScrollEvent);
		void (*ulViewSetDOMReadyCallback)(ULView, ULDOMReadyCallback, void* user);
		void (*ulViewSetWindowObjectReadyCallback)(ULView, ULDOMReadyCallback, void* user);  // same signature
		void (*ulViewSetAddConsoleMessageCallback)(ULView, ULAddConsoleMessageCallback, void* user);
		void (*ulViewSetFailLoadingCallback)(ULView, ULFailLoadingCallback, void* user);
		ULMouseEvent (*ulCreateMouseEvent)(ULMouseEventType, int x, int y, ULMouseButton);
		void (*ulDestroyMouseEvent)(ULMouseEvent);
		ULScrollEvent (*ulCreateScrollEvent)(ULScrollEventType, int dx, int dy);
		void (*ulDestroyScrollEvent)(ULScrollEvent);
		unsigned int (*ulSurfaceGetWidth)(ULSurface);
		unsigned int (*ulSurfaceGetHeight)(ULSurface);
		unsigned int (*ulSurfaceGetRowBytes)(ULSurface);
		void* (*ulSurfaceLockPixels)(ULSurface);
		void (*ulSurfaceUnlockPixels)(ULSurface);
		ULIntRect (*ulSurfaceGetDirtyBounds)(ULSurface);
		void (*ulSurfaceClearDirtyBounds)(ULSurface);
		// JavaScriptCore (exported by WebCore.dll)
		JSStringRef (*JSStringCreateWithUTF8CString)(const char*);
		void (*JSStringRelease)(JSStringRef);
		std::size_t (*JSStringGetMaximumUTF8CStringSize)(JSStringRef);
		std::size_t (*JSStringGetUTF8CString)(JSStringRef, char* buffer, std::size_t bufferSize);
		JSObjectRef (*JSContextGetGlobalObject)(JSContextRef);
		JSObjectRef (*JSObjectMakeFunctionWithCallback)(JSContextRef, JSStringRef name, JSObjectCallAsFunctionCallback);
		void (*JSObjectSetProperty)(JSContextRef, JSObjectRef, JSStringRef name, JSValueRef value, unsigned attributes, JSValueRef* exception);
		JSStringRef (*JSValueToStringCopy)(JSContextRef, JSValueRef, JSValueRef* exception);
		JSValueRef (*JSValueMakeUndefined)(JSContextRef);
	};
}
