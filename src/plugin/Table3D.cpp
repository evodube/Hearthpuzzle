// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// The table in 3D. Everything's built from what the table already has: the pieces' outlines (extruded to card,
// their top edge bevelled), the picture (the table's own texture), the frame's own textures (the moulding band of the
// frame chosen, and its normal map), and a canvas surface drawn here. One light from above with a shadow map for the
// pieces (the frame casts none), a little ambient from the room. Reversed depth, so stacked pieces don't fight.
#include "Table3D.h"
#include "Overlay.h"

#include <DirectXMath.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <imgui.h>

namespace Table3D
{
	using namespace DirectX;

	const char* const kSurfaceNames[] = { "Linen", "Parchment", "Stone", "Slate", "Green baize", "Charcoal" };
	const int         kSurfaceCount = 6;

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

		// ------------------------------------------------------------------ shaders
		constexpr const char* kShader = R"(
cbuffer Frame : register(b0)
{
	float4x4 viewProj;
	float4x4 lightVP;
	float4   lightDir;   // toward the light
	float4   camPos;
	float4   board;      // w, h, ghost (0..1), cell
	float4   surface;    // 1 / tile, light marks (dark surface), inlay darkening, -
};
cbuffer Draw : register(b1)
{
	float4 offset;       // xyz
	float4 band;         // the frame texture's moulding band: u0, u1, v0, v1
};
Texture2D picTex    : register(t0);
Texture2D surfTex   : register(t1);
Texture2D shadowTex : register(t2);
Texture2D frameTex  : register(t3);
Texture2D frameNrm  : register(t4);
SamplerState           samWrap   : register(s0);
SamplerComparisonState samShadow : register(s1);
SamplerState           samClamp  : register(s2);

struct VSIn  { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; float side : TEXCOORD1; float3 tan : TANGENT; };
struct PSIn  { float4 pos : SV_Position; float3 wpos : TEXCOORD0; float3 nrm : NORMAL; float2 uv : TEXCOORD1; float side : TEXCOORD2;
               float3 tan : TANGENT; float4 lpos : TEXCOORD3; };

PSIn VS(VSIn i)
{
	PSIn o;
	float3 w = i.pos + offset.xyz;
	o.wpos = w;
	o.pos = mul(float4(w, 1), viewProj);
	o.nrm = i.nrm;
	o.uv = i.uv;
	o.side = i.side;
	o.tan = i.tan;
	o.lpos = mul(float4(w, 1), lightVP);
	return o;
}

float4 VSShadow(VSIn i) : SV_Position { return mul(float4(i.pos + offset.xyz, 1), lightVP); }

float3 Lin(float3 c) { return pow(abs(c), 2.2); }
float3 Gam(float3 c) { return pow(abs(c), 1.0 / 2.2); }

float Shadow(float4 lp)
{
	float3 p = lp.xyz / lp.w;
	float2 uv = float2(p.x * 0.5 + 0.5, -p.y * 0.5 + 0.5);
	if (any(uv < 0) || any(uv > 1)) return 1;
	float s = 0;
	[unroll] for (int y = -1; y <= 1; y++)
	[unroll] for (int x = -1; x <= 1; x++)
		s += shadowTex.SampleCmpLevelZero(samShadow, uv + float2(x, y) / 2048.0, p.z - 0.0012);
	return s / 9;
}

float3 Light(float3 albedo, float3 n, float3 wpos, float sh, float spec, float gloss)
{
	float3 L = normalize(lightDir.xyz);
	float  ndl = saturate(dot(n, L));
	float3 hemi = lerp(float3(0.10, 0.085, 0.07), float3(0.40, 0.37, 0.33), n.y * 0.5 + 0.5);
	float3 V = normalize(camPos.xyz - wpos);
	float3 H = normalize(L + V);
	float  sp = pow(saturate(dot(n, H)), gloss) * spec;
	return albedo * (hemi + float3(1.0, 0.87, 0.72) * 1.05 * ndl * sh) + float3(1.0, 0.92, 0.8) * sp * sh;
}

float4 PSPiece(PSIn i) : SV_Target
{
	float3 n = normalize(i.nrm);
	float3 pic = Lin(picTex.Sample(samWrap, i.uv).rgb);
	float3 card = float3(0.50, 0.46, 0.40);
	float3 alb = lerp(pic, pic * 0.25 + card * 0.6, i.side);
	return float4(Gam(Light(alb, n, i.wpos, Shadow(i.lpos), i.side > 0.5 ? 0.02 : 0.14, 48)), 1);
}

float4 PSCanvas(PSIn i) : SV_Target
{
	float2 bp = i.wpos.xz;
	float3 alb = Lin(surfTex.Sample(samWrap, bp * surface.x).rgb);
	bool   inBoard = bp.x >= 0 && bp.y >= 0 && bp.x <= board.x && bp.y <= board.y;
	if (inBoard) {
		alb *= 1 - surface.z;
		alb = lerp(alb, Lin(picTex.Sample(samWrap, bp / board.xy).rgb), board.z * 0.3);
	}
	// the board's corners, marked
	float L = board.w * 0.45, o = board.w * 0.08, t = max(board.w * 0.012, 0.9);
	float m = 0;
	float2 cs[4] = { float2(-o, -o), float2(board.x + o, -o), float2(board.x + o, board.y + o), float2(-o, board.y + o) };
	float2 ds[4] = { float2(1, 1), float2(-1, 1), float2(-1, -1), float2(1, -1) };
	[unroll] for (int k = 0; k < 4; k++) {
		float2 d = (bp - cs[k]) * ds[k];
		if ((d.x >= 0 && d.x <= L && abs(d.y) <= t) || (d.y >= 0 && d.y <= L && abs(d.x) <= t)) m = 1;
	}
	alb = lerp(alb, surface.y > 0.5 ? float3(0.70, 0.68, 0.62) : float3(0.03, 0.025, 0.02), m * 0.75);
	return float4(Gam(Light(alb, float3(0, 1, 0), i.wpos, Shadow(i.lpos), 0.02, 8)), 1);
}

float Mirror(float u) { float f = frac(u * 0.5) * 2; return f < 1 ? f : 2 - f; }

float4 PSFrame(PSIn i) : SV_Target
{
	float2 tuv = float2(lerp(band.x, band.y, Mirror(i.uv.x)), lerp(band.z, band.w, saturate(i.uv.y)));
	float3 alb = Lin(frameTex.Sample(samClamp, tuv).rgb);
	float3 n = normalize(i.nrm);
	if (i.side < 0.5) {
		float3 nt = frameNrm.Sample(samClamp, tuv).xyz * 2 - 1;
		float3 T = normalize(i.tan);
		float3 B = -cross(n, T);
		n = normalize(T * nt.x + B * nt.y + n * max(nt.z, 0.2));
	} else {
		alb *= 0.6;
	}
	return float4(Gam(Light(alb, n, i.wpos, 1, 0.22, 36)), 1);
}

// ---- the world behind, blurred (as SkyrimYacht's): a quarter-size copy, blurred both ways twice, drawn back darker
struct FSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
FSOut VSFull(uint id : SV_VertexID)
{
	FSOut o;
	o.uv = float2((id << 1) & 2, id & 2);
	o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
	return o;
}
cbuffer PassCB : register(b2) { float4 passArgs; };  // xy texel, z amount, w direction
float4 PSDown(FSOut i) : SV_Target
{
	float2 t = passArgs.xy;
	float3 c = picTex.Sample(samClamp, i.uv + t * float2(-1, -1)).rgb + picTex.Sample(samClamp, i.uv + t * float2(1, -1)).rgb +
	           picTex.Sample(samClamp, i.uv + t * float2(-1, 1)).rgb + picTex.Sample(samClamp, i.uv + t * float2(1, 1)).rgb;
	return float4(c * 0.25, 1);
}
float4 PSBlur(FSOut i) : SV_Target
{
	const float w[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };
	float2 d = passArgs.w > 0.5 ? float2(0, passArgs.y) : float2(passArgs.x, 0);
	float3 c = picTex.Sample(samClamp, i.uv).rgb * w[0];
	[unroll] for (int k = 1; k < 5; k++)
		c += (picTex.Sample(samClamp, i.uv + d * k * 1.6).rgb + picTex.Sample(samClamp, i.uv - d * k * 1.6).rgb) * w[k];
	return float4(c, 1);
}
float4 PSBack(FSOut i) : SV_Target
{
	float3 c = picTex.Sample(samClamp, i.uv).rgb;
	float  l = dot(c, float3(0.299, 0.587, 0.114));
	c = lerp(float3(l, l, l), c, 0.72) * 0.62;
	return float4(c, passArgs.z);
}
)";

		struct Vertex
		{
			float p[3], n[3], uv[2], side, t[3];
		};

		struct FrameCB
		{
			XMFLOAT4X4 viewProj, lightVP;
			XMFLOAT4   lightDir, camPos, board, surface;
		};
		struct DrawCB
		{
			XMFLOAT4 offset, band;
		};

		ID3D11Device*            g_dev = nullptr;
		ID3D11DeviceContext*     g_ctx = nullptr;
		bool                     g_tried = false, g_ok = false;
		ID3D11VertexShader*      g_vs = nullptr;
		ID3D11VertexShader*      g_vsShadow = nullptr;
		ID3D11PixelShader*       g_psPiece = nullptr;
		ID3D11PixelShader*       g_psCanvas = nullptr;
		ID3D11PixelShader*       g_psFrame = nullptr;
		ID3D11InputLayout*       g_layout = nullptr;
		ID3D11Buffer*            g_cbFrame = nullptr;
		ID3D11Buffer*            g_cbDraw = nullptr;
		ID3D11RasterizerState*   g_rs = nullptr;
		ID3D11RasterizerState*   g_rsShadow = nullptr;
		ID3D11DepthStencilState* g_dss = nullptr;
		ID3D11DepthStencilState* g_dssShadow = nullptr;
		ID3D11BlendState*        g_bs = nullptr;
		ID3D11SamplerState*      g_sWrap = nullptr;
		ID3D11SamplerState*      g_sShadow = nullptr;
		ID3D11SamplerState*      g_sClamp = nullptr;
		ID3D11VertexShader*      g_vsFull = nullptr;
		ID3D11PixelShader*       g_psDown = nullptr;
		ID3D11PixelShader*       g_psBlur = nullptr;
		ID3D11PixelShader*       g_psBack = nullptr;
		ID3D11Buffer*            g_cbPass = nullptr;
		ID3D11BlendState*        g_bsAlpha = nullptr;
		ID3D11DepthStencilState* g_dssOff = nullptr;
		// the blur's: the frame's copy and two quarter-size targets
		ID3D11Texture2D*          g_bg = nullptr;
		ID3D11ShaderResourceView* g_bgSrv = nullptr;
		ID3D11Texture2D*          g_q[2]{};
		ID3D11RenderTargetView*   g_qRtv[2]{};
		ID3D11ShaderResourceView* g_qSrv[2]{};
		UINT                      g_blurW = 0, g_blurH = 0;
		DXGI_FORMAT               g_blurFmt = DXGI_FORMAT_UNKNOWN;
		float                     g_blurAmount = 0.0f;

		// the depth for the main pass (the back buffer's size) and the shadow map
		ID3D11DepthStencilView*   g_dsv = nullptr;
		UINT                      g_dsvW = 0, g_dsvH = 0;
		ID3D11DepthStencilView*   g_shadowDsv = nullptr;
		ID3D11ShaderResourceView* g_shadowSrv = nullptr;
		constexpr UINT            kShadow = 2048;

		// the pieces (one buffer: each piece a range), the canvas and the frame
		ID3D11Buffer* g_vbPieces = nullptr;
		ID3D11Buffer* g_ibPieces = nullptr;
		ID3D11Buffer* g_vbScene = nullptr;
		ID3D11Buffer* g_ibScene = nullptr;
		UINT          g_canvasStart = 0, g_canvasCount = 0, g_frameStart = 0, g_frameCount = 0;
		struct Range
		{
			UINT start = 0, count = 0;
		};
		std::vector<Range> g_pieceRanges;
		std::string        g_cutKey;
		float              g_thick = 4.0f;
		jig::V2            g_tmin, g_tmax;
		float              g_boardW = 1000.0f, g_boardH = 750.0f, g_cell = 100.0f, g_frameB = 150.0f, g_frameH = 36.0f;

		// the look
		ID3D11ShaderResourceView* g_picture = nullptr;  // (the table's: not ours to free)
		int                       g_surfaceIx = -1;
		ID3D11ShaderResourceView* g_surface = nullptr;
		std::string               g_frameStem;
		ID3D11ShaderResourceView* g_frameTex = nullptr;
		ID3D11ShaderResourceView* g_frameNrm = nullptr;
		float                     g_ghost = 0.0f;

		// the view
		XMFLOAT4X4 g_vp, g_ivp, g_lightVP;
		XMFLOAT3   g_eye{};
		float      g_screenW = 1920.0f, g_screenH = 1080.0f;

		// this frame's groups (copied: the callback runs after the table's done with them)
		std::vector<int>   g_pieceGroup;
		std::vector<int>   g_order;
		Groups             g_groups;

		// ------------------------------------------------------------------ set up
		ID3DBlob* Compile(const char* a_entry, const char* a_target)
		{
			ID3DBlob* code = nullptr;
			ID3DBlob* err = nullptr;
			const HRESULT hr = D3DCompile(kShader, std::strlen(kShader), "Table3D", nullptr, nullptr, a_entry, a_target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
			if (FAILED(hr)) {
				spdlog::error("Table3D: {} didn't compile: {}", a_entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
				SafeRelease(err);
				SafeRelease(code);
				return nullptr;
			}
			SafeRelease(err);
			return code;
		}

		bool Init()
		{
			if (g_tried) {
				return g_ok;
			}
			g_tried = true;
			g_dev = static_cast<ID3D11Device*>(Overlay::Device());
			g_ctx = static_cast<ID3D11DeviceContext*>(Overlay::Context());
			if (!g_dev || !g_ctx) {
				return false;
			}
			ID3DBlob* vs = Compile("VS", "vs_5_0");
			ID3DBlob* vss = Compile("VSShadow", "vs_5_0");
			ID3DBlob* pp = Compile("PSPiece", "ps_5_0");
			ID3DBlob* pc = Compile("PSCanvas", "ps_5_0");
			ID3DBlob* pf = Compile("PSFrame", "ps_5_0");
			ID3DBlob* vf = Compile("VSFull", "vs_5_0");
			ID3DBlob* pd = Compile("PSDown", "ps_5_0");
			ID3DBlob* pb = Compile("PSBlur", "ps_5_0");
			ID3DBlob* pk = Compile("PSBack", "ps_5_0");
			if (vf && pd && pb && pk) {
				g_dev->CreateVertexShader(vf->GetBufferPointer(), vf->GetBufferSize(), nullptr, &g_vsFull);
				g_dev->CreatePixelShader(pd->GetBufferPointer(), pd->GetBufferSize(), nullptr, &g_psDown);
				g_dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &g_psBlur);
				g_dev->CreatePixelShader(pk->GetBufferPointer(), pk->GetBufferSize(), nullptr, &g_psBack);
			}
			SafeRelease(vf);
			SafeRelease(pd);
			SafeRelease(pb);
			SafeRelease(pk);
			bool ok = vs && vss && pp && pc && pf;
			if (ok) {
				ok = SUCCEEDED(g_dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vs)) &&
				     SUCCEEDED(g_dev->CreateVertexShader(vss->GetBufferPointer(), vss->GetBufferSize(), nullptr, &g_vsShadow)) &&
				     SUCCEEDED(g_dev->CreatePixelShader(pp->GetBufferPointer(), pp->GetBufferSize(), nullptr, &g_psPiece)) &&
				     SUCCEEDED(g_dev->CreatePixelShader(pc->GetBufferPointer(), pc->GetBufferSize(), nullptr, &g_psCanvas)) &&
				     SUCCEEDED(g_dev->CreatePixelShader(pf->GetBufferPointer(), pf->GetBufferSize(), nullptr, &g_psFrame));
			}
			if (ok) {
				const D3D11_INPUT_ELEMENT_DESC el[] = {
					{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
					{ "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
					{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
					{ "TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 },
					{ "TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0 },
				};
				ok = SUCCEEDED(g_dev->CreateInputLayout(el, 5, vs->GetBufferPointer(), vs->GetBufferSize(), &g_layout));
			}
			SafeRelease(vs);
			SafeRelease(vss);
			SafeRelease(pp);
			SafeRelease(pc);
			SafeRelease(pf);
			if (!ok) {
				spdlog::error("Table3D: the shaders couldn't be set up: the table is drawn flat");
				return false;
			}
			D3D11_BUFFER_DESC bd{};
			bd.Usage = D3D11_USAGE_DYNAMIC;
			bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			bd.ByteWidth = sizeof(FrameCB);
			g_dev->CreateBuffer(&bd, nullptr, &g_cbFrame);
			bd.ByteWidth = sizeof(DrawCB);
			g_dev->CreateBuffer(&bd, nullptr, &g_cbDraw);
			bd.ByteWidth = 16;
			g_dev->CreateBuffer(&bd, nullptr, &g_cbPass);

			D3D11_RASTERIZER_DESC rd{};
			rd.FillMode = D3D11_FILL_SOLID;
			rd.CullMode = D3D11_CULL_NONE;
			rd.DepthClipEnable = TRUE;
			rd.MultisampleEnable = TRUE;
			rd.AntialiasedLineEnable = TRUE;
			g_dev->CreateRasterizerState(&rd, &g_rs);
			rd.DepthBias = 40;
			rd.SlopeScaledDepthBias = 1.5f;
			g_dev->CreateRasterizerState(&rd, &g_rsShadow);

			D3D11_DEPTH_STENCIL_DESC dd{};
			dd.DepthEnable = TRUE;
			dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
			dd.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;  // (reversed: near is 1)
			g_dev->CreateDepthStencilState(&dd, &g_dss);
			dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
			g_dev->CreateDepthStencilState(&dd, &g_dssShadow);

			D3D11_BLEND_DESC bld{};
			bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			g_dev->CreateBlendState(&bld, &g_bs);
			bld.RenderTarget[0].BlendEnable = TRUE;
			bld.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
			bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			bld.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
			bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
			bld.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			g_dev->CreateBlendState(&bld, &g_bsAlpha);
			D3D11_DEPTH_STENCIL_DESC off{};
			g_dev->CreateDepthStencilState(&off, &g_dssOff);

			D3D11_SAMPLER_DESC sd{};
			sd.Filter = D3D11_FILTER_ANISOTROPIC;
			sd.MaxAnisotropy = 8;
			sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
			sd.MaxLOD = D3D11_FLOAT32_MAX;
			g_dev->CreateSamplerState(&sd, &g_sWrap);
			sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			g_dev->CreateSamplerState(&sd, &g_sClamp);
			D3D11_SAMPLER_DESC ss{};
			ss.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
			ss.AddressU = ss.AddressV = ss.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
			ss.BorderColor[0] = ss.BorderColor[1] = ss.BorderColor[2] = ss.BorderColor[3] = 1.0f;
			ss.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
			ss.MaxLOD = D3D11_FLOAT32_MAX;
			g_dev->CreateSamplerState(&ss, &g_sShadow);

			// the shadow map
			D3D11_TEXTURE2D_DESC td{};
			td.Width = td.Height = kShadow;
			td.MipLevels = td.ArraySize = 1;
			td.Format = DXGI_FORMAT_R32_TYPELESS;
			td.SampleDesc.Count = 1;
			td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
			ID3D11Texture2D* st = nullptr;
			if (SUCCEEDED(g_dev->CreateTexture2D(&td, nullptr, &st)) && st) {
				D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
				dv.Format = DXGI_FORMAT_D32_FLOAT;
				dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
				g_dev->CreateDepthStencilView(st, &dv, &g_shadowDsv);
				D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
				sv.Format = DXGI_FORMAT_R32_FLOAT;
				sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
				sv.Texture2D.MipLevels = 1;
				g_dev->CreateShaderResourceView(st, &sv, &g_shadowSrv);
				st->Release();
			}
			g_ok = g_cbFrame && g_cbDraw && g_rs && g_dss && g_dssShadow && g_bs && g_sWrap && g_sShadow && g_sClamp && g_shadowDsv && g_shadowSrv;
			spdlog::info(g_ok ? "Table3D: ready" : "Table3D: couldn't be set up: the table is drawn flat");
			return g_ok;
		}

		UINT g_dsvSamples = 0;
		bool EnsureDepth(UINT a_w, UINT a_h, DXGI_SAMPLE_DESC a_samples)
		{
			if (g_dsv && g_dsvW == a_w && g_dsvH == a_h && g_dsvSamples == a_samples.Count) {
				return true;
			}
			SafeRelease(g_dsv);
			D3D11_TEXTURE2D_DESC td{};
			td.Width = a_w;
			td.Height = a_h;
			td.MipLevels = td.ArraySize = 1;
			td.Format = DXGI_FORMAT_D32_FLOAT;
			td.SampleDesc = a_samples;  // (as the back buffer's)
			td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
			ID3D11Texture2D* t = nullptr;
			if (FAILED(g_dev->CreateTexture2D(&td, nullptr, &t)) || !t) {
				return false;
			}
			g_dev->CreateDepthStencilView(t, nullptr, &g_dsv);
			g_dsvSamples = a_samples.Count;
			t->Release();
			g_dsvW = a_w;
			g_dsvH = a_h;
			return g_dsv != nullptr;
		}

		ID3D11Buffer* MakeBuffer(const void* a_data, UINT a_bytes, UINT a_bind)
		{
			if (!a_bytes) {
				return nullptr;
			}
			D3D11_BUFFER_DESC bd{};
			bd.Usage = D3D11_USAGE_IMMUTABLE;
			bd.BindFlags = a_bind;
			bd.ByteWidth = a_bytes;
			D3D11_SUBRESOURCE_DATA init{ a_data, 0, 0 };
			ID3D11Buffer* b = nullptr;
			g_dev->CreateBuffer(&bd, &init, &b);
			return b;
		}

		// ------------------------------------------------------------------ textures: the frame's (DDS) and the canvas's
		ID3D11ShaderResourceView* LoadDds(const std::filesystem::path& a_path)
		{
			std::ifstream f(a_path, std::ios::binary);
			if (!f) {
				return nullptr;
			}
			std::vector<std::uint8_t> d((std::istreambuf_iterator<char>(f)), {});
			if (d.size() < 128 || std::memcmp(d.data(), "DDS ", 4) != 0) {
				return nullptr;
			}
			auto u32 = [&](std::size_t o) {
				std::uint32_t v = 0;
				std::memcpy(&v, d.data() + o, 4);
				return v;
			};
			const UINT    h = u32(12), w = u32(16);
			UINT          mips = (std::max)(1u, u32(28));
			const auto    pfFlags = u32(80), fourCC = u32(84), bits = u32(88);
			std::size_t   off = 128;
			DXGI_FORMAT   fmt = DXGI_FORMAT_UNKNOWN;
			UINT          block = 0;  // bytes per 4x4 block (0: uncompressed, 4 bytes a pixel)
			auto          cc = [](const char* s) { return static_cast<std::uint32_t>(s[0]) | (s[1] << 8) | (s[2] << 16) | (s[3] << 24); };
			if (pfFlags & 0x4) {
				if (fourCC == cc("DXT1")) {
					fmt = DXGI_FORMAT_BC1_UNORM, block = 8;
				} else if (fourCC == cc("DXT3")) {
					fmt = DXGI_FORMAT_BC2_UNORM, block = 16;
				} else if (fourCC == cc("DXT5")) {
					fmt = DXGI_FORMAT_BC3_UNORM, block = 16;
				} else if (fourCC == cc("ATI2") || fourCC == cc("BC5U")) {
					fmt = DXGI_FORMAT_BC5_UNORM, block = 16;
				} else if (fourCC == cc("DX10") && d.size() >= 148) {
					fmt = static_cast<DXGI_FORMAT>(u32(128));
					off = 148;
					block = (fmt == DXGI_FORMAT_BC1_UNORM || fmt == DXGI_FORMAT_BC1_UNORM_SRGB || fmt == DXGI_FORMAT_BC4_UNORM) ? 8 : 16;
					if (fmt == DXGI_FORMAT_R8G8B8A8_UNORM || fmt == DXGI_FORMAT_B8G8R8A8_UNORM) {
						block = 0;
					}
				}
			} else if (bits == 32) {
				fmt = u32(92) == 0x00FF0000 ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
			}
			if (fmt == DXGI_FORMAT_UNKNOWN || !w || !h) {
				spdlog::warn("Table3D: {} isn't a texture this can read", a_path.filename().string());
				return nullptr;
			}
			std::vector<D3D11_SUBRESOURCE_DATA> subs;
			UINT                                mw = w, mh = h;
			for (UINT m = 0; m < mips; ++m) {
				const UINT pitch = block ? (std::max)(1u, (mw + 3) / 4) * block : mw * 4;
				const UINT rows = block ? (std::max)(1u, (mh + 3) / 4) : mh;
				if (off + static_cast<std::size_t>(pitch) * rows > d.size()) {
					mips = m;
					break;
				}
				subs.push_back({ d.data() + off, pitch, 0 });
				off += static_cast<std::size_t>(pitch) * rows;
				mw = (std::max)(1u, mw / 2);
				mh = (std::max)(1u, mh / 2);
			}
			if (subs.empty()) {
				return nullptr;
			}
			D3D11_TEXTURE2D_DESC td{};
			td.Width = w;
			td.Height = h;
			td.MipLevels = static_cast<UINT>(subs.size());
			td.ArraySize = 1;
			td.Format = fmt;
			td.SampleDesc.Count = 1;
			td.Usage = D3D11_USAGE_IMMUTABLE;
			td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			ID3D11Texture2D* t = nullptr;
			if (FAILED(g_dev->CreateTexture2D(&td, subs.data(), &t)) || !t) {
				return nullptr;
			}
			ID3D11ShaderResourceView* srv = nullptr;
			g_dev->CreateShaderResourceView(t, nullptr, &srv);
			t->Release();
			return srv;
		}

		// A frame's textures: read off its mesh (meshes\Hearthpuzzle\Frames\<stem>.nif names them)
		void LoadFrame(const std::string& a_stem)
		{
			SafeRelease(g_frameTex);
			SafeRelease(g_frameNrm);
			std::error_code ec;
			const auto      nif = std::filesystem::absolute(std::filesystem::path("Data\\meshes\\Hearthpuzzle\\Frames") / (a_stem + ".nif"), ec);
			std::ifstream   f(nif, std::ios::binary);
			if (!f) {
				spdlog::warn("Table3D: no mesh for the frame {}", a_stem);
				return;
			}
			const std::string data((std::istreambuf_iterator<char>(f)), {});
			std::string       col, nrm;
			for (std::size_t at = 0; (at = data.find(".dds", at)) != std::string::npos; at += 4) {
				std::size_t s = at;
				while (s > 0 && static_cast<unsigned char>(data[s - 1]) >= 0x20 && static_cast<unsigned char>(data[s - 1]) < 0x7F) {
					--s;
				}
				std::string path = data.substr(s, at + 4 - s);
				std::string lower = path;
				std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
				if (lower.find("frames\\frame") == std::string::npos) {
					continue;
				}
				(lower.ends_with("_n.dds") ? nrm : col) = path;
			}
			const auto dataDir = std::filesystem::absolute(std::filesystem::path("Data"), ec);
			if (!col.empty()) {
				g_frameTex = LoadDds(dataDir / col);
			}
			if (!nrm.empty()) {
				g_frameNrm = LoadDds(dataDir / nrm);
			}
			spdlog::info("Table3D: the frame {} ({}, {})", a_stem, col, nrm.empty() ? "no normal map" : nrm);
		}

		// The canvas: a weave and a little grain over its own colour (as the prototype's)
		void MakeSurface(int a_ix)
		{
			struct Look
			{
				std::uint8_t base[3], dark[3], light[3];
			};
			static constexpr Look kLooks[6] = {
				{ { 201, 194, 180 }, { 90, 80, 64 }, { 255, 252, 244 } },
				{ { 179, 163, 133 }, { 80, 62, 38 }, { 255, 240, 210 } },
				{ { 143, 139, 132 }, { 40, 38, 34 }, { 235, 232, 225 } },
				{ { 65, 70, 77 }, { 10, 12, 16 }, { 200, 210, 225 } },
				{ { 43, 74, 63 }, { 6, 20, 14 }, { 207, 232, 218 } },
				{ { 43, 41, 38 }, { 0, 0, 0 }, { 235, 225, 210 } },
			};
			const auto&               lk = kLooks[std::clamp(a_ix, 0, 5)];
			constexpr int             N = 512;
			std::vector<std::uint8_t> px(N * N * 4);
			jig::Rng                  rng(97u + a_ix);
			std::vector<float>        rowA(N), colA(N);
			for (int k = 0; k < N; ++k) {
				rowA[k] = (k % 2 == 0) ? 0.05f + rng.Uniform(0.0f, 0.05f) : 0.0f;
				colA[k] = (k % 2 == 0) ? 0.03f + rng.Uniform(0.0f, 0.04f) : 0.0f;
			}
			for (int y = 0; y < N; ++y) {
				for (int x = 0; x < N; ++x) {
					float c[3];
					for (int i = 0; i < 3; ++i) {
						float v = lk.base[i];
						v += (lk.dark[i] - v) * rowA[y];
						v += (lk.light[i] - v) * colA[x];
						c[i] = v;
					}
					const float n = rng.Uniform(-6.0f, 6.0f);
					auto*       p = &px[(static_cast<std::size_t>(y) * N + x) * 4];
					for (int i = 0; i < 3; ++i) {
						p[i] = static_cast<std::uint8_t>(std::clamp(c[i] + n, 0.0f, 255.0f));
					}
					p[3] = 255;
				}
			}
			if (g_surface) {
				Overlay::ReleaseTexture(g_surface);
			}
			g_surface = static_cast<ID3D11ShaderResourceView*>(Overlay::CreatePictureTexture(N, N, px.data()));
			g_surfaceIx = a_ix;
		}

		// ------------------------------------------------------------------ geometry
		void BuildPieces(const jig::Puzzle& a_pz)
		{
			SafeRelease(g_vbPieces);
			SafeRelease(g_ibPieces);
			g_pieceRanges.clear();
			const float cell = (std::min)(a_pz.CellW(), a_pz.CellH());
			const float thick = cell * 0.07f, bevel = cell * 0.022f, bevelH = thick * 0.38f;
			const float bw = a_pz.BoardW(), bh = a_pz.BoardH();
			g_thick = thick;
			std::vector<Vertex>        vs;
			std::vector<std::uint32_t> is;
			for (const auto& p : a_pz.Pieces()) {
				const auto& o = p.outline;
				const int   n = static_cast<int>(o.size());
				Range       r;
				r.start = static_cast<UINT>(is.size());
				if (n < 3) {
					g_pieceRanges.push_back(r);
					continue;
				}
				float area = 0.0f;
				for (int k = 0; k < n; ++k) {
					const auto& a = o[k];
					const auto& b = o[(k + 1) % n];
					area += a.x * b.y - b.x * a.y;
				}
				const float sgn = area > 0.0f ? 1.0f : -1.0f;
				// each point's outward normal (the two edges' either side of it, averaged)
				std::vector<jig::V2> nn(n);
				for (int k = 0; k < n; ++k) {
					const auto& a = o[(k + n - 1) % n];
					const auto& b = o[k];
					const auto& c = o[(k + 1) % n];
					auto        edgeN = [&](jig::V2 u, jig::V2 v) {
                        float tx = v.x - u.x, ty = v.y - u.y;
                        const float l = std::sqrt(tx * tx + ty * ty);
                        if (l < 1e-6f) {
                            return jig::V2{ 0.0f, 0.0f };
                        }
                        return jig::V2{ sgn * ty / l, -sgn * tx / l };
					};
					const auto n1 = edgeN(a, b), n2 = edgeN(b, c);
					float      x = n1.x + n2.x, y = n1.y + n2.y;
					const float l = std::sqrt(x * x + y * y);
					nn[k] = l > 1e-6f ? jig::V2{ x / l, y / l } : n2;
				}
				auto uv = [&](float x, float y) { return std::array<float, 2>{ (p.home.x + x) / bw, (p.home.y + y) / bh }; };
				auto put = [&](float x, float y, float h, float nx, float ny, float nz, float side) {
					const auto t = uv(x, y);
					vs.push_back({ { p.home.x + x, h, p.home.y + y }, { nx, ny, nz }, { t[0], t[1] }, side, { 1, 0, 0 } });
					return static_cast<std::uint32_t>(vs.size() - 1);
				};
				// the top, a little in from the edge
				const std::uint32_t top0 = static_cast<std::uint32_t>(vs.size());
				for (int k = 0; k < n; ++k) {
					put(o[k].x - nn[k].x * bevel, o[k].y - nn[k].y * bevel, thick, 0, 1, 0, 0);
				}
				for (const auto t : p.tris) {
					is.push_back(top0 + t);
				}
				// the bevel, down to the side
				const std::uint32_t ringTop = static_cast<std::uint32_t>(vs.size());
				for (int k = 0; k < n; ++k) {
					const float nx = nn[k].x * 0.62f, nz = nn[k].y * 0.62f;
					put(o[k].x - nn[k].x * bevel, o[k].y - nn[k].y * bevel, thick, nx, 0.78f, nz, 0.05f);
				}
				const std::uint32_t ringLow = static_cast<std::uint32_t>(vs.size());
				for (int k = 0; k < n; ++k) {
					put(o[k].x, o[k].y, thick - bevelH, nn[k].x * 0.62f, 0.78f, nn[k].y * 0.62f, 0.2f);
				}
				// the side, the card's cut edge
				const std::uint32_t sideTop = static_cast<std::uint32_t>(vs.size());
				for (int k = 0; k < n; ++k) {
					put(o[k].x, o[k].y, thick - bevelH, nn[k].x, 0, nn[k].y, 1);
				}
				const std::uint32_t sideLow = static_cast<std::uint32_t>(vs.size());
				for (int k = 0; k < n; ++k) {
					put(o[k].x, o[k].y, 0.0f, nn[k].x, 0, nn[k].y, 1);
				}
				for (int k = 0; k < n; ++k) {
					const std::uint32_t a = k, b = (k + 1) % n;
					for (const auto [hi, lo] : { std::pair{ ringTop, ringLow }, std::pair{ sideTop, sideLow } }) {
						is.insert(is.end(), { hi + a, lo + a, lo + b, hi + a, lo + b, hi + b });
					}
				}
				r.count = static_cast<UINT>(is.size()) - r.start;
				g_pieceRanges.push_back(r);
			}
			g_vbPieces = MakeBuffer(vs.data(), static_cast<UINT>(vs.size() * sizeof(Vertex)), D3D11_BIND_VERTEX_BUFFER);
			g_ibPieces = MakeBuffer(is.data(), static_cast<UINT>(is.size() * sizeof(std::uint32_t)), D3D11_BIND_INDEX_BUFFER);
			spdlog::info("Table3D: {} pieces, {} vertices", a_pz.Pieces().size(), vs.size());
		}

		// The canvas (the table's room, a little more under the frame) and the frame: four mitred lengths of moulding
		void BuildScene(const jig::Puzzle& a_pz)
		{
			SafeRelease(g_vbScene);
			SafeRelease(g_ibScene);
			const auto  tmin = a_pz.TableMin(), tmax = a_pz.TableMax();
			const float pad = 0.02f * (tmax.x - tmin.x);
			const float X0 = tmin.x - pad, X1 = tmax.x + pad, Z0 = tmin.y - pad, Z1 = tmax.y + pad;
			g_tmin = { X0, Z0 };
			g_tmax = { X1, Z1 };
			g_frameB = 0.085f * (X1 - X0);
			g_frameH = g_frameB * 0.24f;
			const float FB = g_frameB, FH = g_frameH;
			std::vector<Vertex>        vs;
			std::vector<std::uint32_t> is;
			auto quad = [&](const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d) {
				const auto s = static_cast<std::uint32_t>(vs.size());
				vs.insert(vs.end(), { a, b, c, d });
				is.insert(is.end(), { s, s + 1, s + 2, s, s + 2, s + 3 });
			};
			// the canvas
			g_canvasStart = 0;
			{
				const float m = FB * 0.5f;
				auto        v = [&](float x, float z) { return Vertex{ { x, 0, z }, { 0, 1, 0 }, { 0, 0 }, 0, { 1, 0, 0 } }; };
				quad(v(X0 - m, Z0 - m), v(X1 + m, Z0 - m), v(X1 + m, Z1 + m), v(X0 - m, Z1 + m));
			}
			g_canvasCount = static_cast<UINT>(is.size());
			g_frameStart = g_canvasCount;
			const float tile = FB * (332.0f / 88.0f);
			struct Side
			{
				float ox, oz, ax, az, nx, nz, len;
			};
			const float ox0 = X0 - FB, ox1 = X1 + FB, oz0 = Z0 - FB, oz1 = Z1 + FB;
			const Side  sides[4] = {
                { ox0, oz0, 1, 0, 0, 1, ox1 - ox0 },
                { ox1, oz0, 0, 1, -1, 0, oz1 - oz0 },
                { ox1, oz1, -1, 0, 0, -1, ox1 - ox0 },
                { ox0, oz1, 0, -1, 1, 0, oz1 - oz0 },
			};
			for (const auto& sd : sides) {
				auto P = [&](float u, float w, float y, float nx, float ny, float nz, float side, float vu, float vv) {
					return Vertex{ { sd.ox + sd.ax * u + sd.nx * w, y, sd.oz + sd.az * u + sd.nz * w }, { nx, ny, nz }, { vu / tile, vv }, side, { sd.ax, 0, sd.az } };
				};
				const float L = sd.len;
				// the top, mitred at both ends
				quad(P(0, 0, FH, 0, 1, 0, 0, 0, 0), P(L, 0, FH, 0, 1, 0, 0, L, 0), P(L - FB, FB, FH, 0, 1, 0, 0, L - FB, 1), P(FB, FB, FH, 0, 1, 0, 0, FB, 1));
				// the outside, down past the canvas
				quad(P(0, 0, -FH, -sd.nx, 0, -sd.nz, 1, 0, 0.02f), P(L, 0, -FH, -sd.nx, 0, -sd.nz, 1, L, 0.02f), P(L, 0, FH, -sd.nx, 0, -sd.nz, 1, L, 0.02f),
					P(0, 0, FH, -sd.nx, 0, -sd.nz, 1, 0, 0.02f));
				// the inside, down to the canvas
				quad(P(FB, FB, 0, sd.nx, 0, sd.nz, 1, FB, 0.98f), P(L - FB, FB, 0, sd.nx, 0, sd.nz, 1, L - FB, 0.98f), P(L - FB, FB, FH, sd.nx, 0, sd.nz, 1, L - FB, 0.98f),
					P(FB, FB, FH, sd.nx, 0, sd.nz, 1, FB, 0.98f));
			}
			g_frameCount = static_cast<UINT>(is.size()) - g_frameStart;
			g_vbScene = MakeBuffer(vs.data(), static_cast<UINT>(vs.size() * sizeof(Vertex)), D3D11_BIND_VERTEX_BUFFER);
			g_ibScene = MakeBuffer(is.data(), static_cast<UINT>(is.size() * sizeof(std::uint32_t)), D3D11_BIND_INDEX_BUFFER);
		}

		// ------------------------------------------------------------------ the view
		constexpr float kFov = 34.0f * XM_PI / 180.0f, kNear = 5.0f, kFar = 30000.0f;

		XMMATRIX MakeVP(const Camera& a_c, float a_w, float a_h, float a_centreY, XMVECTOR* a_eye = nullptr)
		{
			const float cp = std::cos(a_c.pitch);
			const XMVECTOR at = XMVectorSet(a_c.tx, 0, a_c.tz, 1);
			const XMVECTOR eye = XMVectorSet(a_c.tx + a_c.dist * cp * std::sin(a_c.yaw), a_c.dist * std::sin(a_c.pitch), a_c.tz + a_c.dist * cp * std::cos(a_c.yaw), 1);
			if (a_eye) {
				*a_eye = eye;
			}
			const XMMATRIX view = XMMatrixLookAtRH(eye, at, XMVectorSet(0, 1, 0, 0));
			const XMMATRIX proj = XMMatrixPerspectiveFovRH(kFov, a_w / (std::max)(1.0f, a_h), kFar, kNear);  // (reversed depth)
			// the picture's middle moved to a_centreY on the screen (the dock's under the table)
			const float    o = (a_h * 0.5f - a_centreY) / (a_h * 0.5f);
			const XMMATRIX shift(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, o, 0, 1);
			return view * proj * shift;
		}

		XMMATRIX MakeLightVP()
		{
			const float    cx = (g_tmin.x + g_tmax.x) * 0.5f, cz = (g_tmin.y + g_tmax.y) * 0.5f;
			const float    ext = (std::max)(g_tmax.x - g_tmin.x, g_tmax.y - g_tmin.y) * 0.75f + g_frameB;
			const XMVECTOR dir = XMVector3Normalize(XMVectorSet(-0.35f, 1.0f, -0.25f, 0));
			const XMVECTOR at = XMVectorSet(cx, 0, cz, 1);
			const XMVECTOR eye = XMVectorAdd(at, XMVectorScale(dir, ext * 3.0f));
			const XMMATRIX view = XMMatrixLookAtRH(eye, at, XMVectorSet(0, 0, -1, 0));
			return view * XMMatrixOrthographicRH(ext * 2.0f, ext * 2.0f, ext * 0.5f, ext * 6.0f);
		}

		// ------------------------------------------------------------------ drawing (inside ImGui's render)
		void SetDraw(float a_x, float a_y, float a_z, const XMFLOAT4& a_band = { 0, 1, 0, 1 })
		{
			D3D11_MAPPED_SUBRESOURCE m{};
			if (SUCCEEDED(g_ctx->Map(g_cbDraw, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
				auto* cb = static_cast<DrawCB*>(m.pData);
				cb->offset = { a_x, a_y, a_z, 0 };
				cb->band = a_band;
				g_ctx->Unmap(g_cbDraw, 0);
			}
		}

		void DrawPiecesPass()
		{
			for (const int g : g_order) {
				if (g < 0 || g >= static_cast<int>(g_groups.x.size())) {
					continue;
				}
				SetDraw(g_groups.x[g], g_groups.y[g], g_groups.z[g]);
				for (std::size_t i = 0; i < g_pieceGroup.size() && i < g_pieceRanges.size(); ++i) {
					if (g_pieceGroup[i] == g && g_pieceRanges[i].count) {
						g_ctx->DrawIndexed(g_pieceRanges[i].count, g_pieceRanges[i].start, 0);
					}
				}
			}
		}

		void Render()
		{
			if (!g_ok || !g_vbPieces || !g_vbScene) {
				return;
			}
			ID3D11RenderTargetView* rtv = nullptr;
			ID3D11DepthStencilView* oldDsv = nullptr;
			g_ctx->OMGetRenderTargets(1, &rtv, &oldDsv);
			if (!rtv) {
				SafeRelease(oldDsv);
				return;
			}
			ID3D11Resource* res = nullptr;
			rtv->GetResource(&res);
			D3D11_TEXTURE2D_DESC td{};
			if (res) {
				static_cast<ID3D11Texture2D*>(res)->GetDesc(&td);
				res->Release();
			}
			if (!td.Width || !EnsureDepth(td.Width, td.Height, td.SampleDesc)) {
				SafeRelease(rtv);
				SafeRelease(oldDsv);
				return;
			}
			UINT           nvp = 1;
			D3D11_VIEWPORT oldVp{};
			g_ctx->RSGetViewports(&nvp, &oldVp);

			// this frame's constants
			{
				D3D11_MAPPED_SUBRESOURCE m{};
				if (SUCCEEDED(g_ctx->Map(g_cbFrame, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
					auto*      cb = static_cast<FrameCB*>(m.pData);
					XMStoreFloat4x4(&cb->viewProj, XMMatrixTranspose(XMLoadFloat4x4(&g_vp)));
					XMStoreFloat4x4(&cb->lightVP, XMMatrixTranspose(XMLoadFloat4x4(&g_lightVP)));
					cb->lightDir = { -0.35f, 1.0f, -0.25f, 0 };
					cb->camPos = { g_eye.x, g_eye.y, g_eye.z, 1 };
					cb->board = { g_boardW, g_boardH, g_ghost, g_cell };
					cb->surface = { 1.0f / 220.0f, g_surfaceIx >= 3 ? 1.0f : 0.0f, g_surfaceIx >= 3 ? 0.18f : 0.10f, 0 };
					g_ctx->Unmap(g_cbFrame, 0);
				}
			}
			const UINT stride = sizeof(Vertex), zero = 0;
			g_ctx->IASetInputLayout(g_layout);
			g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			ID3D11Buffer* cbs[2] = { g_cbFrame, g_cbDraw };
			g_ctx->VSSetConstantBuffers(0, 2, cbs);
			g_ctx->PSSetConstantBuffers(0, 2, cbs);
			g_ctx->GSSetShader(nullptr, nullptr, 0);
			g_ctx->HSSetShader(nullptr, nullptr, 0);
			g_ctx->DSSetShader(nullptr, nullptr, 0);
			const float blendF[4] = { 0, 0, 0, 0 };
			g_ctx->OMSetBlendState(g_bs, blendF, 0xFFFFFFFF);

			// the shadow map: the pieces, from the light
			{
				ID3D11ShaderResourceView* none[1] = { nullptr };
				g_ctx->PSSetShaderResources(2, 1, none);
				D3D11_VIEWPORT vp{ 0, 0, static_cast<float>(kShadow), static_cast<float>(kShadow), 0, 1 };
				g_ctx->RSSetViewports(1, &vp);
				g_ctx->OMSetRenderTargets(0, nullptr, g_shadowDsv);
				g_ctx->ClearDepthStencilView(g_shadowDsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
				g_ctx->RSSetState(g_rsShadow);
				g_ctx->OMSetDepthStencilState(g_dssShadow, 0);
				g_ctx->VSSetShader(g_vsShadow, nullptr, 0);
				g_ctx->PSSetShader(nullptr, nullptr, 0);
				g_ctx->IASetVertexBuffers(0, 1, &g_vbPieces, &stride, &zero);
				g_ctx->IASetIndexBuffer(g_ibPieces, DXGI_FORMAT_R32_UINT, 0);
				DrawPiecesPass();
			}
			// the table
			D3D11_VIEWPORT vp{ 0, 0, static_cast<float>(td.Width), static_cast<float>(td.Height), 0, 1 };
			g_ctx->RSSetViewports(1, &vp);
			g_ctx->OMSetRenderTargets(1, &rtv, g_dsv);
			g_ctx->ClearDepthStencilView(g_dsv, D3D11_CLEAR_DEPTH, 0.0f, 0);
			g_ctx->RSSetState(g_rs);
			g_ctx->OMSetDepthStencilState(g_dss, 0);
			g_ctx->VSSetShader(g_vs, nullptr, 0);
			ID3D11ShaderResourceView* srvs[5] = { g_picture, g_surface, g_shadowSrv, g_frameTex, g_frameNrm ? g_frameNrm : g_frameTex };
			g_ctx->PSSetShaderResources(0, 5, srvs);
			ID3D11SamplerState* samp[3] = { g_sWrap, g_sShadow, g_sClamp };
			g_ctx->PSSetSamplers(0, 3, samp);

			g_ctx->IASetVertexBuffers(0, 1, &g_vbScene, &stride, &zero);
			g_ctx->IASetIndexBuffer(g_ibScene, DXGI_FORMAT_R32_UINT, 0);
			SetDraw(0, 0, 0);
			g_ctx->PSSetShader(g_psCanvas, nullptr, 0);
			g_ctx->DrawIndexed(g_canvasCount, g_canvasStart, 0);
			if (g_frameTex) {
				SetDraw(0, 0, 0, { 90.0f / 512.0f, 422.0f / 512.0f, 0.0f, 88.0f / 512.0f });
				g_ctx->PSSetShader(g_psFrame, nullptr, 0);
				g_ctx->DrawIndexed(g_frameCount, g_frameStart, 0);
			}
			g_ctx->IASetVertexBuffers(0, 1, &g_vbPieces, &stride, &zero);
			g_ctx->IASetIndexBuffer(g_ibPieces, DXGI_FORMAT_R32_UINT, 0);
			g_ctx->PSSetShader(g_psPiece, nullptr, 0);
			DrawPiecesPass();

			// back as ImGui had it (it sets the rest itself: ImDrawCallback_ResetRenderState)
			ID3D11ShaderResourceView* none[5] = {};
			g_ctx->PSSetShaderResources(0, 5, none);
			g_ctx->OMSetRenderTargets(1, &rtv, oldDsv);
			g_ctx->RSSetViewports(1, &oldVp);
			SafeRelease(rtv);
			SafeRelease(oldDsv);
		}

		DXGI_FORMAT Typed(DXGI_FORMAT a_f)
		{
			switch (a_f) {
			case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
			case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
			case DXGI_FORMAT_B8G8R8X8_TYPELESS: return DXGI_FORMAT_B8G8R8X8_UNORM;
			case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
			case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
			default: return a_f;
			}
		}

		void FreeBlur()
		{
			SafeRelease(g_bgSrv);
			SafeRelease(g_bg);
			for (int k = 0; k < 2; ++k) {
				SafeRelease(g_qSrv[k]);
				SafeRelease(g_qRtv[k]);
				SafeRelease(g_q[k]);
			}
			g_blurW = g_blurH = 0;
		}

		bool BlurTargets(const D3D11_TEXTURE2D_DESC& a_back)
		{
			if (g_bg && g_blurW == a_back.Width && g_blurH == a_back.Height && g_blurFmt == a_back.Format) {
				return true;
			}
			FreeBlur();
			D3D11_TEXTURE2D_DESC bd = a_back;
			bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			bd.MiscFlags = 0;
			bd.CPUAccessFlags = 0;
			bd.Usage = D3D11_USAGE_DEFAULT;
			bd.SampleDesc = { 1, 0 };
			bd.MipLevels = bd.ArraySize = 1;
			D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
			sv.Format = Typed(a_back.Format);
			sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			sv.Texture2D.MipLevels = 1;
			bool ok = SUCCEEDED(g_dev->CreateTexture2D(&bd, nullptr, &g_bg)) && SUCCEEDED(g_dev->CreateShaderResourceView(g_bg, &sv, &g_bgSrv));
			D3D11_TEXTURE2D_DESC qd{};
			qd.Width = (std::max)(1u, a_back.Width / 4);
			qd.Height = (std::max)(1u, a_back.Height / 4);
			qd.MipLevels = qd.ArraySize = 1;
			qd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			qd.SampleDesc.Count = 1;
			qd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
			for (int k = 0; k < 2 && ok; ++k) {
				ok = SUCCEEDED(g_dev->CreateTexture2D(&qd, nullptr, &g_q[k])) && SUCCEEDED(g_dev->CreateRenderTargetView(g_q[k], nullptr, &g_qRtv[k])) &&
				     SUCCEEDED(g_dev->CreateShaderResourceView(g_q[k], nullptr, &g_qSrv[k]));
			}
			if (!ok) {
				spdlog::warn("Table3D: no blur behind the table (back buffer format {})", static_cast<int>(a_back.Format));
				FreeBlur();
				return false;
			}
			g_blurW = a_back.Width;
			g_blurH = a_back.Height;
			g_blurFmt = a_back.Format;
			return true;
		}

		void FullScreen(ID3D11RenderTargetView* a_rtv, UINT a_w, UINT a_h, ID3D11PixelShader* a_ps, ID3D11ShaderResourceView* a_src, const float (&a_pass)[4],
			ID3D11BlendState* a_bs)
		{
			D3D11_VIEWPORT vp{ 0, 0, static_cast<float>(a_w), static_cast<float>(a_h), 0, 1 };
			g_ctx->RSSetViewports(1, &vp);
			g_ctx->OMSetRenderTargets(1, &a_rtv, nullptr);
			const float bf[4] = {};
			g_ctx->OMSetBlendState(a_bs, bf, 0xFFFFFFFF);
			D3D11_MAPPED_SUBRESOURCE m{};
			if (SUCCEEDED(g_ctx->Map(g_cbPass, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
				std::memcpy(m.pData, a_pass, 16);
				g_ctx->Unmap(g_cbPass, 0);
			}
			g_ctx->PSSetConstantBuffers(2, 1, &g_cbPass);
			g_ctx->PSSetShader(a_ps, nullptr, 0);
			g_ctx->PSSetShaderResources(0, 1, &a_src);
			g_ctx->Draw(3, 0);
			ID3D11ShaderResourceView* none = nullptr;
			g_ctx->PSSetShaderResources(0, 1, &none);
		}

		// The game's frame, blurred and darkened, drawn back over itself (before anything of ours)
		void RenderBlur()
		{
			if (!g_ok || !g_vsFull || !g_psDown || !g_psBlur || !g_psBack || g_blurAmount <= 0.001f) {
				return;
			}
			ID3D11RenderTargetView* rtv = nullptr;
			ID3D11DepthStencilView* oldDsv = nullptr;
			g_ctx->OMGetRenderTargets(1, &rtv, &oldDsv);
			if (!rtv) {
				SafeRelease(oldDsv);
				return;
			}
			ID3D11Resource* res = nullptr;
			rtv->GetResource(&res);
			D3D11_TEXTURE2D_DESC td{};
			if (res) {
				static_cast<ID3D11Texture2D*>(res)->GetDesc(&td);
			}
			UINT           nvp = 1;
			D3D11_VIEWPORT oldVp{};
			g_ctx->RSGetViewports(&nvp, &oldVp);
			if (res && td.Width && BlurTargets(td)) {
				if (td.SampleDesc.Count > 1) {
					g_ctx->ResolveSubresource(g_bg, 0, res, 0, Typed(td.Format));
				} else {
					g_ctx->CopyResource(g_bg, res);
				}
				const UINT qw = (std::max)(1u, td.Width / 4), qh = (std::max)(1u, td.Height / 4);
				g_ctx->IASetInputLayout(nullptr);
				g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
				g_ctx->VSSetShader(g_vsFull, nullptr, 0);
				g_ctx->GSSetShader(nullptr, nullptr, 0);
				g_ctx->RSSetState(g_rs);
				g_ctx->OMSetDepthStencilState(g_dssOff, 0);
				ID3D11SamplerState* samp[3] = { g_sWrap, g_sShadow, g_sClamp };
				g_ctx->PSSetSamplers(0, 3, samp);
				const float down[4] = { 1.0f / td.Width, 1.0f / td.Height, 0, 0 };
				FullScreen(g_qRtv[0], qw, qh, g_psDown, g_bgSrv, down, g_bs);
				for (int k = 0; k < 2; ++k) {
					const float h[4] = { 1.0f / qw, 1.0f / qh, 0, 0 }, v[4] = { 1.0f / qw, 1.0f / qh, 0, 1 };
					FullScreen(g_qRtv[1], qw, qh, g_psBlur, g_qSrv[0], h, g_bs);
					FullScreen(g_qRtv[0], qw, qh, g_psBlur, g_qSrv[1], v, g_bs);
				}
				const float b[4] = { 0, 0, g_blurAmount, 0 };
				FullScreen(rtv, td.Width, td.Height, g_psBack, g_qSrv[0], b, g_bsAlpha);
			}
			SafeRelease(res);
			g_ctx->OMSetRenderTargets(1, &rtv, oldDsv);
			g_ctx->RSSetViewports(1, &oldVp);
			SafeRelease(rtv);
			SafeRelease(oldDsv);
		}

		void BlurCallback(const ImDrawList*, const ImDrawCmd*)
		{
			__try {
				RenderBlur();
			} __except (Overlay::SehFilter(GetExceptionInformation(), "Table3D blur")) {
				g_blurAmount = 0.0f;
				g_vsFull = nullptr;  // (no blur from now on)
			}
		}

		void Callback(const ImDrawList*, const ImDrawCmd*)
		{
			__try {
				Render();
			} __except (Overlay::SehFilter(GetExceptionInformation(), "Table3D")) {
				g_ok = false;  // (drawn flat from now on)
			}
		}
	}

	bool Ready() { return Init(); }

	void SetPuzzle(const jig::Puzzle& a_pz)
	{
		if (!Init()) {
			return;
		}
		const auto key = fmt::format("{}x{}:{}:{}x{}", a_pz.Cols(), a_pz.Rows(), a_pz.Seed(), a_pz.BoardW(), a_pz.BoardH());
		if (key == g_cutKey && g_vbPieces) {
			return;
		}
		g_cutKey = key;
		g_boardW = a_pz.BoardW();
		g_boardH = a_pz.BoardH();
		g_cell = (std::min)(a_pz.CellW(), a_pz.CellH());
		BuildPieces(a_pz);
		BuildScene(a_pz);
		XMStoreFloat4x4(&g_lightVP, MakeLightVP());
	}

	void SetLook(void* a_pictureSrv, const char* a_frameStem, int a_surface, float a_ghost)
	{
		if (!Init()) {
			return;
		}
		g_picture = static_cast<ID3D11ShaderResourceView*>(a_pictureSrv);
		if (a_frameStem && g_frameStem != a_frameStem) {
			g_frameStem = a_frameStem;
			LoadFrame(g_frameStem);
		}
		if (a_surface != g_surfaceIx || !g_surface) {
			MakeSurface(a_surface);
		}
		g_ghost = a_ghost;
	}

	void SetView(const Camera& a_cam, float a_w, float a_h, float a_centreY)
	{
		XMVECTOR       eye;
		const XMMATRIX vp = MakeVP(a_cam, a_w, a_h, a_centreY, &eye);
		XMStoreFloat4x4(&g_vp, vp);
		XMVECTOR det;
		XMStoreFloat4x4(&g_ivp, XMMatrixInverse(&det, vp));
		XMStoreFloat3(&g_eye, eye);
		g_screenW = a_w;
		g_screenH = a_h;
	}

	float FitDistance(const jig::Puzzle& a_pz, Camera a_cam, float a_w, float a_h, float a_centreY, float a_roomW, float a_roomH)
	{
		const auto  tmin = a_pz.TableMin(), tmax = a_pz.TableMax();
		const float pad = 0.02f * (tmax.x - tmin.x), fb = 0.085f * (tmax.x - tmin.x + 2 * pad);
		const float x0 = tmin.x - pad - fb, x1 = tmax.x + pad + fb, z0 = tmin.y - pad - fb, z1 = tmax.y + pad + fb;
		a_cam.tx = (x0 + x1) * 0.5f;
		a_cam.tz = (z0 + z1) * 0.5f;
		// grown or shrunk until the frame's corners fit the room
		float d = (x1 - x0) * 1.6f;
		for (int it = 0; it < 24; ++it) {
			a_cam.dist = d;
			const XMMATRIX vp = MakeVP(a_cam, a_w, a_h, a_centreY);
			float          minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
			for (const float x : { x0, x1 }) {
				for (const float z : { z0, z1 }) {
					const XMVECTOR p = XMVector3TransformCoord(XMVectorSet(x, 0, z, 1), vp);
					const float    sx = (XMVectorGetX(p) * 0.5f + 0.5f) * a_w, sy = (0.5f - XMVectorGetY(p) * 0.5f) * a_h;
					minX = (std::min)(minX, sx);
					maxX = (std::max)(maxX, sx);
					minY = (std::min)(minY, sy);
					maxY = (std::max)(maxY, sy);
				}
			}
			const float k = (std::max)((maxX - minX) / a_roomW, (maxY - minY) / a_roomH);
			if (std::fabs(k - 1.0f) < 0.01f) {
				break;
			}
			d *= std::clamp(k, 0.5f, 2.0f);
		}
		return d;
	}

	bool ScreenToTable(float a_sx, float a_sy, float a_y, jig::V2& a_out)
	{
		const float    nx = a_sx / g_screenW * 2.0f - 1.0f, ny = 1.0f - a_sy / g_screenH * 2.0f;
		const XMMATRIX ivp = XMLoadFloat4x4(&g_ivp);
		const XMVECTOR a = XMVector3TransformCoord(XMVectorSet(nx, ny, 1.0f, 1), ivp);   // (near: depth 1)
		const XMVECTOR b = XMVector3TransformCoord(XMVectorSet(nx, ny, 0.25f, 1), ivp);  // further along
		const XMVECTOR dir = XMVectorSubtract(b, a);
		const float    dy = XMVectorGetY(dir);
		if (std::fabs(dy) < 1e-6f) {
			return false;
		}
		const float t = (a_y - XMVectorGetY(a)) / dy;
		if (t < 0.0f) {
			return false;
		}
		const XMVECTOR p = XMVectorAdd(a, XMVectorScale(dir, t));
		a_out = { XMVectorGetX(p), XMVectorGetZ(p) };
		return true;
	}

	ImVec2 TableToScreen(jig::V2 a_p, float a_y)
	{
		const XMVECTOR p = XMVector3TransformCoord(XMVectorSet(a_p.x, a_y, a_p.y, 1), XMLoadFloat4x4(&g_vp));
		return ImVec2((XMVectorGetX(p) * 0.5f + 0.5f) * g_screenW, (0.5f - XMVectorGetY(p) * 0.5f) * g_screenH);
	}

	void CameraPos(float& a_x, float& a_y, float& a_z)
	{
		a_x = g_eye.x;
		a_y = g_eye.y;
		a_z = g_eye.z;
	}

	bool DrawBlur(ImDrawList* a_dl, float a_amount)
	{
		if (!Init() || !g_vsFull || a_amount <= 0.001f) {
			return false;
		}
		g_blurAmount = std::clamp(a_amount, 0.0f, 1.0f);
		a_dl->AddCallback(BlurCallback, nullptr);
		a_dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
		return true;
	}

	float PieceHeight(const jig::Puzzle& a_pz) { return (std::min)(a_pz.CellW(), a_pz.CellH()) * 0.07f; }

	void Draw(ImDrawList* a_dl, const jig::Puzzle& a_pz, const Groups& a_groups)
	{
		if (!g_ok) {
			return;
		}
		g_groups = a_groups;
		g_order = a_pz.DrawOrder();
		g_pieceGroup.resize(a_pz.Pieces().size());
		for (std::size_t i = 0; i < a_pz.Pieces().size(); ++i) {
			g_pieceGroup[i] = a_pz.Pieces()[i].group;
		}
		a_dl->AddCallback(Callback, nullptr);
		a_dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
	}
}
