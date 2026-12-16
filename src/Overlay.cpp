// See Overlay.h. This file is the only one that includes Windows / D3D11 headers (they define macros such as
// GetObject that clash with CommonLib names), so it only touches the game through BSGraphics::Renderer.
#include "Overlay.h"

#include "UltralightApi.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <objbase.h>

#include <atomic>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>

#pragma comment(lib, "d3dcompiler.lib")

namespace Ashan::Overlay
{
	namespace
	{
		template <class T>
		void SafeRelease(T*& a_p)
		{
			if (a_p) {
				a_p->Release();
				a_p = nullptr;
			}
		}

		// ---- shared state (guarded by g_lock unless noted) ---------------------------------------------------------
		std::mutex                         g_lock;
		std::map<std::string, std::string> g_scriptsByChannel;
		std::deque<std::string>            g_scripts;
		std::vector<std::string>           g_commands;
		struct MouseEv
		{
			int  kind;  // 0 move, 1 down, 2 up, 3 wheel
			int  x, y, button;
		};
		std::deque<MouseEv> g_mouse;

		std::atomic<bool> g_visible{ false };
		std::atomic<bool> g_mouseDivide{ true };  // mouse in CSS pixels (calibrated against the page at load)
		std::atomic<bool> g_ready{ false };
		std::atomic<int>  g_viewW{ 0 }, g_viewH{ 0 };
		std::string       g_problem = "not started";  // g_lock

		// ---- render-thread state ------------------------------------------------------------------------------------
		UL::Api       ul{};
		bool          g_ulTried = false;
		UL::ULRenderer g_renderer = nullptr;
		UL::ULView     g_view = nullptr;

		ID3D11Device*             g_device = nullptr;
		ID3D11DeviceContext*      g_ctx = nullptr;
		IDXGISwapChain*           g_swap = nullptr;
		ID3D11Texture2D*          g_tex = nullptr;
		ID3D11ShaderResourceView* g_srv = nullptr;
		ID3D11VertexShader*       g_vs = nullptr;
		ID3D11PixelShader*        g_ps = nullptr;
		ID3D11SamplerState*       g_samp = nullptr;
		ID3D11BlendState*         g_blend = nullptr;
		ID3D11RasterizerState*    g_rast = nullptr;
		ID3D11DepthStencilState*  g_depth = nullptr;
		ID3D11RenderTargetView*   g_rtv = nullptr;
		ID3D11Texture2D*          g_rtvTex = nullptr;  // the back buffer the RTV was made for (not owned)
		bool                      g_d3dFailed = false;

		void SetProblem(std::string a_p)
		{
			std::scoped_lock l(g_lock);
			if (g_problem != a_p) {
				SKSE::log::info("ui: {}", a_p.empty() ? "overlay running" : a_p);
			}
			g_problem = std::move(a_p);
		}

		std::filesystem::path PluginDir()
		{
			HMODULE self = nullptr;
			GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCWSTR>(&PluginDir), &self);
			wchar_t buf[MAX_PATH * 2]{};
			GetModuleFileNameW(self, buf, static_cast<DWORD>(std::size(buf)));
			return std::filesystem::path(buf).parent_path();
		}

		std::string Utf8(const std::filesystem::path& a_p)
		{
			const auto u = a_p.u8string();
			return std::string(u.begin(), u.end());
		}

		// ---- Ultralight ---------------------------------------------------------------------------------------------
		bool LoadApi(const std::filesystem::path& a_bin)
		{
			// Dependency order; full paths with the altered search path so each finds its siblings in AshanUI\bin
			// without touching the process-wide DLL search path.
			HMODULE mods[4]{};
			const wchar_t* names[4] = { L"UltralightCore.dll", L"WebCore.dll", L"Ultralight.dll", L"AppCore.dll" };
			for (int i = 0; i < 4; ++i) {
				const auto p = a_bin / names[i];
				mods[i] = LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
				if (!mods[i]) {
					SetProblem(std::format("UI off: could not load {} (error {})", Utf8(p), GetLastError()));
					return false;
				}
			}
			bool        ok = true;
			std::string missing;
			auto        get = [&](auto& a_fn, const char* a_name) {
                FARPROC f = nullptr;
                for (auto* m : mods) {
                    if ((f = GetProcAddress(m, a_name)) != nullptr) {
                        break;
                    }
                }
                if (!f) {
                    ok = false;
                    missing += std::string(missing.empty() ? "" : ", ") + a_name;
                }
                a_fn = reinterpret_cast<std::remove_reference_t<decltype(a_fn)>>(f);
			};
#define UL_GET(n) get(ul.n, #n)
			UL_GET(ulEnablePlatformFontLoader);
			UL_GET(ulEnablePlatformFileSystem);
			UL_GET(ulEnableDefaultLogger);
			UL_GET(ulVersionString);
			UL_GET(ulCreateString);
			UL_GET(ulDestroyString);
			UL_GET(ulStringGetData);
			UL_GET(ulStringGetLength);
			UL_GET(ulCreateConfig);
			UL_GET(ulDestroyConfig);
			UL_GET(ulConfigSetResourcePathPrefix);
			UL_GET(ulConfigSetCachePath);
			UL_GET(ulConfigSetAnimationTimerDelay);
			UL_GET(ulCreateRenderer);
			UL_GET(ulDestroyRenderer);
			UL_GET(ulUpdate);
			UL_GET(ulRender);
			UL_GET(ulCreateViewConfig);
			UL_GET(ulDestroyViewConfig);
			UL_GET(ulViewConfigSetIsAccelerated);
			UL_GET(ulViewConfigSetIsTransparent);
			UL_GET(ulViewConfigSetInitialDeviceScale);
			UL_GET(ulViewConfigSetInitialFocus);
			UL_GET(ulCreateView);
			UL_GET(ulDestroyView);
			UL_GET(ulViewLoadURL);
			UL_GET(ulViewGetSurface);
			UL_GET(ulViewLockJSContext);
			UL_GET(ulViewUnlockJSContext);
			UL_GET(ulViewEvaluateScript);
			UL_GET(ulViewFocus);
			UL_GET(ulViewFireMouseEvent);
			UL_GET(ulViewFireScrollEvent);
			UL_GET(ulViewSetDOMReadyCallback);
			UL_GET(ulViewSetWindowObjectReadyCallback);
			UL_GET(ulViewSetAddConsoleMessageCallback);
			UL_GET(ulViewSetFailLoadingCallback);
			UL_GET(ulCreateMouseEvent);
			UL_GET(ulDestroyMouseEvent);
			UL_GET(ulCreateScrollEvent);
			UL_GET(ulDestroyScrollEvent);
			UL_GET(ulSurfaceGetWidth);
			UL_GET(ulSurfaceGetHeight);
			UL_GET(ulSurfaceGetRowBytes);
			UL_GET(ulSurfaceLockPixels);
			UL_GET(ulSurfaceUnlockPixels);
			UL_GET(ulSurfaceGetDirtyBounds);
			UL_GET(ulSurfaceClearDirtyBounds);
			UL_GET(JSStringCreateWithUTF8CString);
			UL_GET(JSStringRelease);
			UL_GET(JSStringGetMaximumUTF8CStringSize);
			UL_GET(JSStringGetUTF8CString);
			UL_GET(JSContextGetGlobalObject);
			UL_GET(JSObjectMakeFunctionWithCallback);
			UL_GET(JSObjectSetProperty);
			UL_GET(JSValueToStringCopy);
			UL_GET(JSValueMakeUndefined);
#undef UL_GET
			if (!ok) {
				SetProblem("UI off: Ultralight is missing " + missing + " (wrong SDK version in AshanUI\\bin?)");
			}
			return ok;
		}

		std::string ToStd(UL::ULString a_s)
		{
			if (!a_s) {
				return {};
			}
			return std::string(ul.ulStringGetData(a_s), ul.ulStringGetLength(a_s));
		}

		struct ULStr
		{
			UL::ULString s;
			explicit ULStr(const std::string& a_t) :
				s(ul.ulCreateString(a_t.c_str())) {}
			~ULStr() { ul.ulDestroyString(s); }
			ULStr(const ULStr&) = delete;
			ULStr& operator=(const ULStr&) = delete;
		};

		// ashanSend(text): the page's only way to talk to the game.
		UL::JSValueRef JsSend(UL::JSContextRef a_ctx, UL::JSObjectRef, UL::JSObjectRef, std::size_t a_argc, const UL::JSValueRef a_argv[],
			UL::JSValueRef*)
		{
			if (a_argc >= 1) {
				if (auto js = ul.JSValueToStringCopy(a_ctx, a_argv[0], nullptr)) {
					const auto  n = ul.JSStringGetMaximumUTF8CStringSize(js);
					std::string text(n, '\0');
					const auto  w = ul.JSStringGetUTF8CString(js, text.data(), n);
					text.resize(w > 0 ? w - 1 : 0);
					ul.JSStringRelease(js);
					std::scoped_lock l(g_lock);
					if (g_commands.size() < 4096) {
						g_commands.push_back(std::move(text));
					}
				}
			}
			return ul.JSValueMakeUndefined(a_ctx);
		}

		// The page's window object exists but none of its scripts have run: give it ashanSend now, so the page can
		// talk to the game from its first line.
		void OnWindowObject(void*, UL::ULView a_view, unsigned long long, bool a_main, UL::ULString)
		{
			if (!a_main) {
				return;
			}
			auto ctx = ul.ulViewLockJSContext(a_view);
			auto name = ul.JSStringCreateWithUTF8CString("ashanSend");
			auto fn = ul.JSObjectMakeFunctionWithCallback(ctx, name, JsSend);
			ul.JSObjectSetProperty(ctx, ul.JSContextGetGlobalObject(ctx), name, reinterpret_cast<UL::JSValueRef>(fn), 0, nullptr);
			ul.JSStringRelease(name);
			ul.ulViewUnlockJSContext(a_view);
		}

		void OnDOMReady(void*, UL::ULView, unsigned long long, bool a_main, UL::ULString a_url)
		{
			if (!a_main) {
				return;
			}
			SKSE::log::info("ui: page ready ({})", ToStd(a_url));
			g_ready = true;
			SetProblem("");
			// Scripts queued before the page existed are dropped; the page asks for its state with "ready".
			std::scoped_lock l(g_lock);
			g_scripts.clear();
		}

		void OnConsole(void*, UL::ULView, int, int a_level, UL::ULString a_msg, unsigned int a_line, unsigned int, UL::ULString a_src)
		{
			SKSE::log::info("ui js{}: {} ({}:{})", a_level == UL::kMessageLevel_Error ? " ERROR" : a_level == UL::kMessageLevel_Warning ? " warning" : "",
				ToStd(a_msg), ToStd(a_src), a_line);
		}

		void OnFail(void*, UL::ULView, unsigned long long, bool, UL::ULString a_url, UL::ULString a_desc, UL::ULString, int a_code)
		{
			SetProblem(std::format("UI page failed to load: {} ({} {})", ToStd(a_url), a_code, ToStd(a_desc)));
		}

		bool StartUltralight(int a_w, int a_h)
		{
			const auto base = PluginDir() / "AshanUI";
			std::error_code ec;
			if (!std::filesystem::exists(base / "ui" / "index.html", ec)) {
				SetProblem("UI off: " + Utf8(base / "ui" / "index.html") + " not found");
				return false;
			}
			if (!LoadApi(base / "bin")) {
				return false;
			}
			const auto logDir = SKSE::log::log_directory();
			ul.ulEnablePlatformFontLoader();
			{
				ULStr b(Utf8(base) + "\\");
				ul.ulEnablePlatformFileSystem(b.s);
			}
			{
				ULStr lp(Utf8((logDir ? *logDir : base) / "AshanUI_Ultralight.log"));
				ul.ulEnableDefaultLogger(lp.s);
			}
			auto cfg = ul.ulCreateConfig();
			{
				ULStr pre("resources/");
				ul.ulConfigSetResourcePathPrefix(cfg, pre.s);
				ULStr cache(Utf8(base / "cache"));
				ul.ulConfigSetCachePath(cfg, cache.s);
			}
			ul.ulConfigSetAnimationTimerDelay(cfg, 1.0 / 60.0);
			g_renderer = ul.ulCreateRenderer(cfg);
			ul.ulDestroyConfig(cfg);
			if (!g_renderer) {
				SetProblem("UI off: Ultralight renderer could not start (see AshanUI_Ultralight.log)");
				return false;
			}
			auto vc = ul.ulCreateViewConfig();
			ul.ulViewConfigSetIsAccelerated(vc, false);
			ul.ulViewConfigSetIsTransparent(vc, true);
			// The page is laid out at 1600 x 900 (the Draft E canvas); this scales it to the screen height.
			ul.ulViewConfigSetInitialDeviceScale(vc, (std::max)(0.5, a_h / 900.0));
			ul.ulViewConfigSetInitialFocus(vc, true);
			g_view = ul.ulCreateView(g_renderer, static_cast<unsigned>(a_w), static_cast<unsigned>(a_h), vc, nullptr);
			ul.ulDestroyViewConfig(vc);
			if (!g_view) {
				SetProblem("UI off: Ultralight view could not be created");
				return false;
			}
			ul.ulViewSetWindowObjectReadyCallback(g_view, OnWindowObject, nullptr);
			ul.ulViewSetDOMReadyCallback(g_view, OnDOMReady, nullptr);
			ul.ulViewSetAddConsoleMessageCallback(g_view, OnConsole, nullptr);
			ul.ulViewSetFailLoadingCallback(g_view, OnFail, nullptr);
			ul.ulViewFocus(g_view);
			{
				ULStr url("file:///ui/index.html");
				ul.ulViewLoadURL(g_view, url.s);
			}
			SKSE::log::info("ui: Ultralight {} started, view {}x{} (scale {:.3f}), files in {}", ul.ulVersionString(), a_w, a_h, a_h / 900.0, Utf8(base));
			SetProblem("UI page loading");
			return true;
		}

		// ---- D3D11 --------------------------------------------------------------------------------------------------
		constexpr const char* kShader = R"(
Texture2D    uiTex  : register(t0);
SamplerState uiSamp : register(s0);
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut vs_main(uint id : SV_VertexID)
{
	VSOut o;
	float2 uv = float2((id << 1) & 2, id & 2);
	o.uv = uv;
	o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
	return o;
}
float4 ps_main(VSOut i) : SV_Target { return uiTex.Sample(uiSamp, i.uv); }
)";

		bool CreateD3DObjects(int a_w, int a_h)
		{
			ID3DBlob* vsb = nullptr;
			ID3DBlob* psb = nullptr;
			ID3DBlob* err = nullptr;
			if (FAILED(D3DCompile(kShader, std::strlen(kShader), "AshanUI", nullptr, nullptr, "vs_main", "vs_5_0", 0, 0, &vsb, &err)) ||
				FAILED(D3DCompile(kShader, std::strlen(kShader), "AshanUI", nullptr, nullptr, "ps_main", "ps_5_0", 0, 0, &psb, &err))) {
				SetProblem(std::string("UI off: shader compile failed: ") + (err ? static_cast<const char*>(err->GetBufferPointer()) : "?"));
				SafeRelease(err);
				SafeRelease(vsb);
				SafeRelease(psb);
				return false;
			}
			bool ok = SUCCEEDED(g_device->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vs)) &&
			          SUCCEEDED(g_device->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_ps));
			SafeRelease(vsb);
			SafeRelease(psb);

			D3D11_TEXTURE2D_DESC td{};
			td.Width = static_cast<UINT>(a_w);
			td.Height = static_cast<UINT>(a_h);
			td.MipLevels = 1;
			td.ArraySize = 1;
			td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;  // Ultralight: BGRA, premultiplied, already sRGB-encoded
			td.SampleDesc.Count = 1;
			td.Usage = D3D11_USAGE_DEFAULT;
			td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			ok = ok && SUCCEEDED(g_device->CreateTexture2D(&td, nullptr, &g_tex)) && SUCCEEDED(g_device->CreateShaderResourceView(g_tex, nullptr, &g_srv));

			D3D11_SAMPLER_DESC sd{};
			sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;  // the view is exactly the back buffer size
			sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			sd.MaxLOD = D3D11_FLOAT32_MAX;
			ok = ok && SUCCEEDED(g_device->CreateSamplerState(&sd, &g_samp));

			D3D11_BLEND_DESC bd{};
			auto&            rt = bd.RenderTarget[0];
			rt.BlendEnable = TRUE;
			rt.SrcBlend = D3D11_BLEND_ONE;  // premultiplied alpha
			rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			rt.BlendOp = D3D11_BLEND_OP_ADD;
			rt.SrcBlendAlpha = D3D11_BLEND_ONE;
			rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
			rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
			rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			ok = ok && SUCCEEDED(g_device->CreateBlendState(&bd, &g_blend));

			D3D11_RASTERIZER_DESC rd{};
			rd.FillMode = D3D11_FILL_SOLID;
			rd.CullMode = D3D11_CULL_NONE;
			rd.DepthClipEnable = TRUE;
			ok = ok && SUCCEEDED(g_device->CreateRasterizerState(&rd, &g_rast));

			D3D11_DEPTH_STENCIL_DESC dd{};
			dd.DepthEnable = FALSE;
			dd.StencilEnable = FALSE;
			ok = ok && SUCCEEDED(g_device->CreateDepthStencilState(&dd, &g_depth));
			if (!ok) {
				SetProblem("UI off: could not create the D3D11 objects");
			}
			return ok;
		}

		// Everything the draw touches, saved and restored (the game, ENB, ReShade and Community Shaders all expect
		// their state back).
		struct StateBackup
		{
			UINT                      scissorCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
			UINT                      viewportCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
			D3D11_RECT                scissors[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
			D3D11_VIEWPORT            viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
			ID3D11RasterizerState*    rast = nullptr;
			ID3D11BlendState*         blend = nullptr;
			FLOAT                     blendFactor[4]{};
			UINT                      sampleMask = 0;
			ID3D11DepthStencilState*  depth = nullptr;
			UINT                      stencilRef = 0;
			ID3D11ShaderResourceView* psSrv = nullptr;
			ID3D11SamplerState*       psSamp = nullptr;
			ID3D11PixelShader*        ps = nullptr;
			ID3D11VertexShader*       vs = nullptr;
			ID3D11GeometryShader*     gs = nullptr;
			ID3D11HullShader*         hs = nullptr;
			ID3D11DomainShader*       ds = nullptr;
			ID3D11ClassInstance*      psInst[256]{};
			ID3D11ClassInstance*      vsInst[256]{};
			ID3D11ClassInstance*      gsInst[256]{};
			ID3D11ClassInstance*      hsInst[256]{};
			ID3D11ClassInstance*      dsInst[256]{};
			UINT                      psInstN = 256, vsInstN = 256, gsInstN = 256, hsInstN = 256, dsInstN = 256;
			D3D11_PRIMITIVE_TOPOLOGY  topology{};
			ID3D11Buffer*             ib = nullptr;
			DXGI_FORMAT               ibFormat{};
			UINT                      ibOffset = 0;
			ID3D11Buffer*             vb = nullptr;
			UINT                      vbStride = 0, vbOffset = 0;
			ID3D11InputLayout*        layout = nullptr;
			ID3D11RenderTargetView*   rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
			ID3D11DepthStencilView*   dsv = nullptr;

			void Save(ID3D11DeviceContext* c)
			{
				c->RSGetScissorRects(&scissorCount, scissors);
				c->RSGetViewports(&viewportCount, viewports);
				c->RSGetState(&rast);
				c->OMGetBlendState(&blend, blendFactor, &sampleMask);
				c->OMGetDepthStencilState(&depth, &stencilRef);
				c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
				c->PSGetShaderResources(0, 1, &psSrv);
				c->PSGetSamplers(0, 1, &psSamp);
				c->PSGetShader(&ps, psInst, &psInstN);
				c->VSGetShader(&vs, vsInst, &vsInstN);
				c->GSGetShader(&gs, gsInst, &gsInstN);
				c->HSGetShader(&hs, hsInst, &hsInstN);
				c->DSGetShader(&ds, dsInst, &dsInstN);
				c->IAGetPrimitiveTopology(&topology);
				c->IAGetIndexBuffer(&ib, &ibFormat, &ibOffset);
				c->IAGetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset);
				c->IAGetInputLayout(&layout);
			}
			void Restore(ID3D11DeviceContext* c)
			{
				c->RSSetScissorRects(scissorCount, scissors);
				c->RSSetViewports(viewportCount, viewports);
				c->RSSetState(rast);
				c->OMSetBlendState(blend, blendFactor, sampleMask);
				c->OMSetDepthStencilState(depth, stencilRef);
				c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, dsv);
				c->PSSetShaderResources(0, 1, &psSrv);
				c->PSSetSamplers(0, 1, &psSamp);
				c->PSSetShader(ps, psInst, psInstN);
				c->VSSetShader(vs, vsInst, vsInstN);
				c->GSSetShader(gs, gsInst, gsInstN);
				c->HSSetShader(hs, hsInst, hsInstN);
				c->DSSetShader(ds, dsInst, dsInstN);
				c->IASetPrimitiveTopology(topology);
				c->IASetIndexBuffer(ib, ibFormat, ibOffset);
				c->IASetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset);
				c->IASetInputLayout(layout);
				SafeRelease(rast);
				SafeRelease(blend);
				SafeRelease(depth);
				for (auto*& r : rtvs) {
					SafeRelease(r);
				}
				SafeRelease(dsv);
				SafeRelease(psSrv);
				SafeRelease(psSamp);
				SafeRelease(ps);
				SafeRelease(vs);
				SafeRelease(gs);
				SafeRelease(hs);
				SafeRelease(ds);
				for (UINT i = 0; i < psInstN; ++i) SafeRelease(psInst[i]);
				for (UINT i = 0; i < vsInstN; ++i) SafeRelease(vsInst[i]);
				for (UINT i = 0; i < gsInstN; ++i) SafeRelease(gsInst[i]);
				for (UINT i = 0; i < hsInstN; ++i) SafeRelease(hsInst[i]);
				for (UINT i = 0; i < dsInstN; ++i) SafeRelease(dsInst[i]);
				SafeRelease(ib);
				SafeRelease(vb);
				SafeRelease(layout);
			}
		};

		bool EnsureBackBufferRTV()
		{
			ID3D11Texture2D* bb = nullptr;
			if (FAILED(g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb))) || !bb) {
				return false;
			}
			if (bb != g_rtvTex || !g_rtv) {
				SafeRelease(g_rtv);
				g_rtvTex = bb;
				if (FAILED(g_device->CreateRenderTargetView(bb, nullptr, &g_rtv))) {
					g_rtv = nullptr;
				}
			}
			bb->Release();
			return g_rtv != nullptr;
		}

		// ---- the hand-over between the two threads -------------------------------------------------------------------
		// The UI thread copies each changed rectangle of Ultralight's bitmap into g_frame and widens g_dirty; the
		// render thread uploads g_dirty from g_frame. Neither ever touches the other's API.
		std::mutex                g_pixLock;
		std::vector<std::uint8_t> g_frame;  // BGRA, g_viewW * 4 bytes a row
		UL::ULIntRect             g_dirty{ 0, 0, 0, 0 };

		// UI thread.
		void CopyDirtyOut()
		{
			auto surf = ul.ulViewGetSurface(g_view);
			if (!surf) {
				return;
			}
			auto      r = ul.ulSurfaceGetDirtyBounds(surf);
			const int w = (std::min)(static_cast<int>(ul.ulSurfaceGetWidth(surf)), g_viewW.load());
			const int h = (std::min)(static_cast<int>(ul.ulSurfaceGetHeight(surf)), g_viewH.load());
			r.left = (std::clamp)(r.left, 0, w);
			r.right = (std::clamp)(r.right, 0, w);
			r.top = (std::clamp)(r.top, 0, h);
			r.bottom = (std::clamp)(r.bottom, 0, h);
			if (r.right <= r.left || r.bottom <= r.top) {
				return;
			}
			const auto rowBytes = ul.ulSurfaceGetRowBytes(surf);
			auto*      px = static_cast<const std::uint8_t*>(ul.ulSurfaceLockPixels(surf));
			if (px) {
				std::scoped_lock l(g_pixLock);
				const size_t     dstRow = static_cast<size_t>(g_viewW.load()) * 4;
				const size_t     bytes = static_cast<size_t>(r.right - r.left) * 4;
				for (int y = r.top; y < r.bottom; ++y) {
					std::memcpy(g_frame.data() + y * dstRow + static_cast<size_t>(r.left) * 4, px + static_cast<size_t>(y) * rowBytes + static_cast<size_t>(r.left) * 4,
						bytes);
				}
				if (g_dirty.right <= g_dirty.left) {
					g_dirty = r;
				} else {
					g_dirty.left = (std::min)(g_dirty.left, r.left);
					g_dirty.top = (std::min)(g_dirty.top, r.top);
					g_dirty.right = (std::max)(g_dirty.right, r.right);
					g_dirty.bottom = (std::max)(g_dirty.bottom, r.bottom);
				}
			}
			ul.ulSurfaceUnlockPixels(surf);
			ul.ulSurfaceClearDirtyBounds(surf);
		}

		// Render thread.
		void Upload()
		{
			std::scoped_lock l(g_pixLock);
			const auto       r = g_dirty;
			if (r.right <= r.left || r.bottom <= r.top || g_frame.empty()) {
				return;
			}
			const UINT rowBytes = static_cast<UINT>(g_viewW.load()) * 4;
			D3D11_BOX  box{ static_cast<UINT>(r.left), static_cast<UINT>(r.top), 0, static_cast<UINT>(r.right), static_cast<UINT>(r.bottom), 1 };
			g_ctx->UpdateSubresource(g_tex, 0, &box, g_frame.data() + static_cast<size_t>(r.top) * rowBytes + static_cast<size_t>(r.left) * 4, rowBytes, 0);
			g_dirty = { 0, 0, 0, 0 };
		}

		void Draw()
		{
			if (!EnsureBackBufferRTV()) {
				return;
			}
			StateBackup b;
			b.Save(g_ctx);
			D3D11_VIEWPORT vp{ 0, 0, static_cast<float>(g_viewW.load()), static_cast<float>(g_viewH.load()), 0, 1 };
			g_ctx->RSSetViewports(1, &vp);
			g_ctx->RSSetState(g_rast);
			const float bf[4]{};
			g_ctx->OMSetBlendState(g_blend, bf, 0xFFFFFFFF);
			g_ctx->OMSetDepthStencilState(g_depth, 0);
			g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
			g_ctx->IASetInputLayout(nullptr);
			g_ctx->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
			g_ctx->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);
			g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			g_ctx->VSSetShader(g_vs, nullptr, 0);
			g_ctx->GSSetShader(nullptr, nullptr, 0);
			g_ctx->HSSetShader(nullptr, nullptr, 0);
			g_ctx->DSSetShader(nullptr, nullptr, 0);
			g_ctx->PSSetShader(g_ps, nullptr, 0);
			g_ctx->PSSetShaderResources(0, 1, &g_srv);
			g_ctx->PSSetSamplers(0, 1, &g_samp);
			g_ctx->Draw(3, 0);
			b.Restore(g_ctx);
		}

		// ---- the UI thread -------------------------------------------------------------------------------------------
		// Ultralight (WebKit underneath) must be driven from the one thread that created it. Skyrim renders on more than
		// one thread over a session (a loader thread during the splash screen, the main thread later), so Ultralight
		// gets a thread of its own and the frame hook only uploads finished pixels. (0.3.0 ran Ultralight inside the
		// frame hook and crashed when the game's rendering moved threads.)
		std::atomic<bool> g_threadStarted{ false };

		void PumpOnce()
		{
			std::vector<std::string> scripts;
			std::deque<MouseEv>      mouse;
			{
				std::scoped_lock l(g_lock);
				if (g_ready) {
					scripts.assign(g_scripts.begin(), g_scripts.end());
					for (auto& [ch, js] : g_scriptsByChannel) {
						scripts.push_back(std::move(js));
					}
					g_scriptsByChannel.clear();
					g_scripts.clear();
				}
				mouse.swap(g_mouse);
			}
			for (const auto& m : mouse) {
				if (m.kind == 3) {
					auto e = ul.ulCreateScrollEvent(UL::kScrollEventType_ScrollByPixel, 0, m.y);
					ul.ulViewFireScrollEvent(g_view, e);
					ul.ulDestroyScrollEvent(e);
					continue;
				}
				const auto btn = m.kind == 0 ? UL::kMouseButton_None : m.button == 1 ? UL::kMouseButton_Right : m.button == 2 ? UL::kMouseButton_Middle : UL::kMouseButton_Left;
				const auto type = m.kind == 0 ? UL::kMouseEventType_MouseMoved : m.kind == 1 ? UL::kMouseEventType_MouseDown : UL::kMouseEventType_MouseUp;
				// Views take mouse positions in CSS (device-independent) pixels, as AppCore's own windows send them.
				const double sc = g_mouseDivide ? (std::max)(0.5, g_viewH.load() / 900.0) : 1.0;
				auto e = ul.ulCreateMouseEvent(type, static_cast<int>(m.x / sc), static_cast<int>(m.y / sc), btn);
				ul.ulViewFireMouseEvent(g_view, e);
				ul.ulDestroyMouseEvent(e);
			}
			for (const auto& js : scripts) {
				ULStr        s(js);
				UL::ULString exc = nullptr;
				ul.ulViewEvaluateScript(g_view, s.s, &exc);
				if (exc) {
					if (const auto e = ToStd(exc); !e.empty()) {
						SKSE::log::info("ui js ERROR in pushed script: {} | {}", e, js.substr(0, 160));
					}
				}
			}
			ul.ulUpdate(g_renderer);
			ul.ulRender(g_renderer);
			CopyDirtyOut();
		}

		void UiThread(int a_w, int a_h)
		{
			SKSE::log::info("ui: Ultralight thread {} started", GetCurrentThreadId());
			CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // a plain worker thread: give COM users (fonts) an apartment
			if (!StartUltralight(a_w, a_h)) {
				return;
			}
			using namespace std::chrono;
			auto next = steady_clock::now();
			while (true) {
				PumpOnce();
				// ~60 updates a second (the free licence's cap anyway); input and pushes wait at most one tick.
				next += microseconds(16667);
				const auto now = steady_clock::now();
				if (next < now) {
					next = now;
				}
				std::this_thread::sleep_until(next);
			}
		}

		// Render thread (whichever thread the game renders on this frame).
		void FrameUI()
		{
			if (g_d3dFailed || !g_device) {
				return;
			}
			if (!g_ulTried) {
				g_ulTried = true;
				DXGI_SWAP_CHAIN_DESC sd{};
				if (!g_swap || FAILED(g_swap->GetDesc(&sd)) || sd.BufferDesc.Width == 0) {
					SetProblem("UI off: no swap chain");
					g_d3dFailed = true;
					return;
				}
				const int w = static_cast<int>(sd.BufferDesc.Width), h = static_cast<int>(sd.BufferDesc.Height);
				g_viewW = w;
				g_viewH = h;
				{
					std::scoped_lock l(g_pixLock);
					g_frame.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0);
				}
				if (!CreateD3DObjects(w, h)) {
					g_d3dFailed = true;
					return;
				}
				std::thread(UiThread, w, h).detach();
				g_threadStarted = true;
			}
			Upload();
			if (g_visible && g_ready) {
				Draw();
			}
		}

		// ---- hooks --------------------------------------------------------------------------------------------------
		struct D3DInitHook
		{
			static void thunk()
			{
				func();
				auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
				auto* window = renderer ? RE::BSGraphics::Renderer::GetCurrentRenderWindow() : nullptr;
				g_device = reinterpret_cast<ID3D11Device*>(RE::BSGraphics::Renderer::GetDevice());
				g_swap = window ? reinterpret_cast<IDXGISwapChain*>(window->swapChain) : nullptr;
				if (g_device) {
					g_device->GetImmediateContext(&g_ctx);
				}
				SKSE::log::info("ui: D3D11 device {} context {} swap chain {}", static_cast<void*>(g_device), static_cast<void*>(g_ctx), static_cast<void*>(g_swap));
				if (!g_device || !g_ctx || !g_swap) {
					SetProblem("UI off: D3D11 device not found");
					g_d3dFailed = true;
				}
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct FrameHook
		{
			static void thunk(std::uint32_t a_timer)
			{
				func(a_timer);
				FrameUI();
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void Install()
	{
		auto& t = SKSE::GetTrampoline();
		// BSGraphics::InitD3D's call to create the device (+0x275 on 1.6/1.7) and the frame end's call at +0x9:
		// the sites ImGui-based SKSE plugins (and Community Shaders) chain onto; write_call keeps the chain.
		const REL::Relocation<std::uintptr_t> d3dInit{ REL::ID(77226), 0x275 };
		const REL::Relocation<std::uintptr_t> frame{ REL::ID(77246), 0x9 };
		D3DInitHook::func = t.write_call<5>(d3dInit.address(), D3DInitHook::thunk);
		FrameHook::func = t.write_call<5>(frame.address(), FrameHook::thunk);
		SKSE::log::info("ui: render hooks installed");
	}

	bool        Ready() { return g_ready.load(); }
	std::string Problem()
	{
		std::scoped_lock l(g_lock);
		return g_problem;
	}
	void SetVisible(bool a_v) { g_visible = a_v; }
	void SetMouseInCssPixels(bool a_css) { g_mouseDivide = a_css; }
	bool MouseInCssPixels() { return g_mouseDivide.load(); }
	int  ViewWidth() { return g_viewW.load(); }
	int  ViewHeight() { return g_viewH.load(); }

	void PostScript(std::string a_js, const char* a_channel)
	{
		std::scoped_lock l(g_lock);
		if (a_channel) {
			g_scriptsByChannel[a_channel] = std::move(a_js);
		} else if (g_scripts.size() < 512) {
			g_scripts.push_back(std::move(a_js));
		}
	}

	void MouseMove(int a_x, int a_y)
	{
		std::scoped_lock l(g_lock);
		// Coalesce moves: only the newest position matters.
		if (!g_mouse.empty() && g_mouse.back().kind == 0) {
			g_mouse.back() = { 0, a_x, a_y, 0 };
		} else {
			g_mouse.push_back({ 0, a_x, a_y, 0 });
		}
	}
	void MouseButton(int a_x, int a_y, int a_button, bool a_down)
	{
		std::scoped_lock l(g_lock);
		g_mouse.push_back({ a_down ? 1 : 2, a_x, a_y, a_button });
	}
	void MouseWheel(int a_dy)
	{
		std::scoped_lock l(g_lock);
		g_mouse.push_back({ 3, 0, a_dy, 0 });
	}

	std::vector<std::string> TakeCommands()
	{
		std::scoped_lock         l(g_lock);
		std::vector<std::string> out;
		out.swap(g_commands);
		return out;
	}
}
