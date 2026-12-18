// The Real3D's pictures on the GPU (SDL_GPU): the same layers, tests and shading as the CPU's rasteriser
// (src/video/r3d_raster.cpp), whose comments say what each part does. Compiled by tools/gpu/shaders.sh with
// DXC into SPIR-V and DXIL, and from the SPIR-V into MSL with SPIRV-Cross, into src/gpu/r3d_shaders.h.
//
// Entry points (one per -D):
//   VS_POLY   the polygons: their clip positions and attributes worked out by the CPU (r3d_gpu.cpp)
//   FS_POLY   their pixels: FS_LAYER 0 the opaque layer (base, the two translucent layers cleared, its depth as
//             a colour too), 1 or 2 a translucent layer (only in front of the opaque layer's depth); FS_QUADS
//             too: a whole quad's pixels from its four corners (quad rendering, as the CPU's draw_tri), its depth
//             written
//   VS_QUAD   a rectangle in clip space (the uniforms')
//   FS_FOG    the fog layers: a colour, with the spotlight on fog's ellipse
//   FS_OUT    the three layers put together into one premultiplied picture
//   FS_COLOUR the whole picture through an arcade monitor's colours (the host's CRT colours, SDL's renderer's
//             own vertex shader in front: its colour and texture coordinate in)

#ifdef __spirv__
#define BIND(n, s) [[vk::binding(n, s)]]
#define COMBINED [[vk::combinedImageSampler]]
#else
#define BIND(n, s)
#define COMBINED
#endif

struct Draw
{
	float4 colour;      // rgb (the translator map's x16 in), a: the polygon's translucency times the nodes' alpha
	uint flags;         // see F_ below
	int format, tx, ty;
	int tw, th, page, wrap;   // wrap: u in bits 0-1, v in 2-3
	float levels, shininess, spec_value, fog_intensity;
	uint vp;
	float flip;         // a flipbook's step before mixed in (0: none), its picture at flip_x, flip_y
	int flip_x, flip_y;
};

struct Vp
{
	float4 sun;         // xyz, w intensity
	float4 light;       // x ambient, y sun clamp (1/0)
	float4 spot_ellipse;
	float4 spot_range;  // xy
	float4 spot_colour, spot_fog_colour;
	float4 fog;         // rgb colour, a density
	float4 fog2;        // x start, y attenuation, z ambient
};

static const uint F_TEXTURED = 1, F_ALPHA_TEST = 2, F_TEX_ALPHA = 4, F_LIGHTING = 8, F_FIXED = 16, F_SMOOTH = 32,
	F_SPECULAR = 64, F_INVERTED = 128;

static const int MIP_X[12] = { 0, 1024, 1536, 1792, 1920, 1984, 2016, 2032, 2040, 2044, 2046, 2047 };
static const int MIP_Y[11] = { 0, 512, 768, 896, 960, 992, 1008, 1016, 1020, 1022, 1023 };

#if defined(VS_POLY) || defined(FS_POLY)
struct PolyV
{
	float4 pos : SV_Position;
	float3 view : TEXCOORD0;
	float3 normal : TEXCOORD1;
	float4 misc : TEXCOORD2;    // u, v, fixed shade, back-face test
	float lodbase : TEXCOORD3;
	nointerpolation uint draw : TEXCOORD4;
	nointerpolation uint quad : TEXCOORD5;   // a whole quad's in the quads buffer (FS_QUADS), or ~0
};
#endif

#ifdef VS_POLY
struct VsIn
{
	float4 clip : TEXCOORD0;
	float3 view : TEXCOORD1;
	float3 normal : TEXCOORD2;
	float4 misc : TEXCOORD3;
	float lodbase : TEXCOORD4;
	uint draw : TEXCOORD5;
	uint quad : TEXCOORD6;
};
PolyV main(VsIn i)
{
	PolyV o;
	o.pos = i.clip;
	o.view = i.view;
	o.normal = i.normal;
	o.misc = i.misc;
	o.lodbase = i.lodbase;
	o.draw = i.draw;
	o.quad = i.quad;
	return o;
}
#endif

#ifdef FS_POLY
COMBINED BIND(0, 2) Texture2D<float4> odepth : register(t0, space2);
COMBINED BIND(0, 2) SamplerState odepth_s : register(s0, space2);
BIND(1, 2) ByteAddressBuffer texram : register(t1, space2);
// (raw buffers, read by byte offset: SDL_GPU's Direct3D 12 binds every storage buffer as a raw view, and a raw view
// in a structured buffer's slot is undefined there: some cards, an AMD Radeon 780M and a GTX 970, drew nothing)
BIND(2, 2) ByteAddressBuffer draws : register(t2, space2);
BIND(3, 2) ByteAddressBuffer vps : register(t3, space2);
BIND(0, 3) cbuffer Frame : register(b0, space3)
{
	float gx, xscale, yscale, frame_pad;
};
#ifdef FS_QUADS
// the whole quads: each 256 bytes, its corners' x, y (the target's pixels), 1/w and a pad, then each corner's 11
// attributes over w (view position, normal, u, v, fixed shade, back-face test, LOD base) and a pad
BIND(4, 2) ByteAddressBuffer quads : register(t4, space2);
static const float NEAR = 1e-3;   // (r3d_gpu.cpp's: a polygon's depth is NEAR / w)

// a quad's 1/w at a point as split along one diagonal (0: corners 0-2, 1: 1-3), as the CPU's split_depth
float split_depth(float2 c[4], float iw[4], int diag, float2 p)
{
	const int a = diag, e = diag + 2, b1 = (diag + 1) & 3, b2 = (diag + 3) & 3;
	const float2 ae = c[e] - c[a];
	const float side = ae.x * (p.y - c[a].y) - ae.y * (p.x - c[a].x);
	const float s1 = ae.x * (c[b1].y - c[a].y) - ae.y * (c[b1].x - c[a].x);
	const int b = (side > 0) == (s1 > 0) ? b1 : b2;
	const float2 ab = c[b] - c[a], ap = p - c[a];
	const float ar = ab.x * ae.y - ae.x * ab.y;
	if (!(abs(ar) > 1e-12)) return 0;
	const float l1 = (ap.x * ae.y - ae.x * ap.y) / ar, l2 = (ab.x * ap.y - ap.x * ab.y) / ar;
	return iw[a] + l1 * (iw[b] - iw[a]) + l2 * (iw[e] - iw[a]);
}

// a point's mean value coordinates in a quad, as the CPU's quad_weights (r3d_raster.cpp)
void quad_weights(float2 c[4], float2 p, out float l[4])
{
	float2 s[4];
	float r[4];
	[unroll] for (int k = 0; k < 4; k++) {
		s[k] = c[k] - p;
		r[k] = length(s[k]);
	}
	[unroll] for (int k2 = 0; k2 < 4; k2++) l[k2] = 0;
	[unroll] for (int k3 = 0; k3 < 4; k3++)
		if (r[k3] < 1e-5) { l[k3] = 1; return; }   // on a corner
	float th[4];
	[unroll] for (int k4 = 0; k4 < 4; k4++) {
		const int n = (k4 + 1) & 3;
		const float cr = s[k4].x * s[n].y - s[k4].y * s[n].x, dt = dot(s[k4], s[n]);
		const float den = r[k4] * r[n] + dt;
		if (den <= 1e-6 * r[k4] * r[n]) {   // on the edge from k4 to n
			const float t = r[k4] / (r[k4] + r[n]);
			l[k4] = 1 - t;
			l[n] = t;
			return;
		}
		th[k4] = cr / den;
	}
	float sum = 0;
	[unroll] for (int k5 = 0; k5 < 4; k5++) {
		l[k5] = (th[(k5 + 3) & 3] + th[k5]) / r[k5];
		sum += l[k5];
	}
	if (!(abs(sum) > 1e-20)) { [unroll] for (int k6 = 0; k6 < 4; k6++) l[k6] = 0.25; return; }
	[unroll] for (int k7 = 0; k7 < 4; k7++) l[k7] /= sum;
}
#endif

float4 decode(int type, uint v)
{
	float4 c = 0;
	if (type == 0) {
		c = float4(((v >> 10) & 31) / 31.0, ((v >> 5) & 31) / 31.0, (v & 31) / 31.0, 1.0 - float((v >> 15) & 1));
	} else if (type == 1) { float g = (v & 15) / 15.0; c = float4(g, g, g, ((v >> 4) & 15) / 15.0); }
	else if (type == 2) { float g = ((v >> 4) & 15) / 15.0; c = float4(g, g, g, (v & 15) / 15.0); }
	else if (type == 3) { float g = ((v >> 8) & 15) / 15.0; c = float4(g, g, g, ((v >> 12) & 15) / 15.0); }
	else if (type == 4) { float g = ((v >> 12) & 15) / 15.0; c = float4(g, g, g, ((v >> 8) & 15) / 15.0); }
	else if (type == 5) { uint b = v & 0xFF; float g = b / 255.0; c = float4(g, g, g, b == 255 ? 0.0 : 1.0); }
	else if (type == 6) { uint b = (v >> 8) & 0xFF; float g = b / 255.0; c = float4(g, g, g, b == 255 ? 0.0 : 1.0); }
	else if (type == 7) { c = float4(((v >> 12) & 15) / 15.0, ((v >> 8) & 15) / 15.0, ((v >> 4) & 15) / 15.0, (v & 15) / 15.0); }
	else if (type >= 8 && type <= 11) { uint n = (v >> ((type - 8) * 4)) & 15; float g = n / 15.0; c = float4(g, g, g, n == 15 ? 0.0 : 1.0); }
	return c;
}

float fract_(float x) { return x - floor(x); }

float tex_locations(int wrap, float size, float u, out float u0, out float u1)
{
	const float texel = 1.0 / size, half_ = 0.5 / size;
	if (wrap == 0) {
		u = u * size - 0.5;
		u0 = fract_((floor(u) + 0.5) / size);
		u1 = fract_(u0 + texel);
		return fract_(u);
	}
	if (wrap == 1) {
		u = fract_(u) * size - 0.5;
	} else {
		float m = u - 2.0 * floor(u / 2.0);
		float odd = floor(m);
		u = odd > 0 ? 1.0 - fract_(u) : fract_(u);
		u = u * size - 0.5;
	}
	u0 = (floor(u) + 0.5) / size;
	u1 = u0 + texel;
	if (u0 < 0) u0 = 0;
	if (u1 >= 1) u1 = 1 - half_;
	return fract_(u);
}

float4 fetch(Draw d, int page, int level, int x, int y)
{
	x &= int(2047u >> uint(level));
	y &= int(1023u >> uint(level));
	uint at = uint(page * 1024 + MIP_Y[level] + y) * 2048u + uint(MIP_X[level] + x);
	uint w = texram.Load((at >> 1) * 4);
	return decode(d.format, (w >> ((at & 1) * 16)) & 0xFFFF);
}

float4 bilinear(Draw d, int page, int level, float u, float v)
{
	const float sw = float(d.tw >> level), sh = float(d.th >> level);
	const int px = d.tx >> level, py = d.ty >> level;
	float u0, u1, v0, v1;
	float a = tex_locations(d.wrap & 3, sw, u, u0, u1);
	float b = tex_locations((d.wrap >> 2) & 3, sh, v, v0, v1);
	int x0 = int(u0 * sw + px), x1 = int(u1 * sw + px), y0 = int(v0 * sh + py), y1 = int(v1 * sh + py);
	float4 p00 = fetch(d, page, level, x0, y0), p10 = fetch(d, page, level, x1, y0);
	float4 p01 = fetch(d, page, level, x0, y1), p11 = fetch(d, page, level, x1, y1);
	if (d.flags & F_ALPHA_TEST) {
		if (p00.a > p10.a) p10.rgb = p00.rgb;
		if (p00.a > p01.a) p01.rgb = p00.rgb;
		if (p10.a > p00.a) p00.rgb = p10.rgb;
		if (p10.a > p11.a) p11.rgb = p10.rgb;
		if (p01.a > p00.a) p00.rgb = p01.rgb;
		if (p01.a > p11.a) p11.rgb = p01.rgb;
		if (p11.a > p01.a) p01.rgb = p11.rgb;
		if (p11.a > p10.a) p10.rgb = p11.rgb;
	}
	return lerp(lerp(p00, p10, a), lerp(p01, p11, a), b);
}

struct FsOut
{
#if FS_LAYER == 0
	float4 base : SV_Target0;
	float4 t1 : SV_Target1;
	float4 t2 : SV_Target2;
	float4 depth : SV_Target3;
#else
	float4 t : SV_Target0;
#endif
#ifdef FS_QUADS
	float z : SV_Depth;
#endif
};

FsOut main(PolyV i)
{
	FsOut o;
	float wi = 1.0 / i.pos.w;   // (SV_Position.w is w: the reciprocal of GLSL's gl_FragCoord.w)
	float wd = wi;   // (the depth tested and kept: a whole quad's front, below)
#ifdef FS_QUADS
	o.z = i.pos.z;
	if (i.quad != 0xFFFFFFFFu) {
		// a whole quad: depth and attributes from its four corners by the pixel's mean value coordinates
		const uint at = i.quad * 256;
		float2 c[4];
		float iw[4];
		[unroll] for (int k = 0; k < 4; k++) {
			const float4 q = asfloat(quads.Load4(at + k * 16));
			c[k] = q.xy;
			iw[k] = q.z;
		}
		float l[4];
		quad_weights(c, i.pos.xy, l);
		wi = l[0] * iw[0] + l[1] * iw[1] + l[2] * iw[2] + l[3] * iw[3];
		if (!(wi > 0))
			discard;
		float4 a0 = 0, a1 = 0, a2 = 0;
		[unroll] for (int k2 = 0; k2 < 4; k2++) {
			const uint b = at + 64 + k2 * 48;
			a0 += l[k2] * asfloat(quads.Load4(b));
			a1 += l[k2] * asfloat(quads.Load4(b + 16));
			a2 += l[k2] * asfloat(quads.Load4(b + 32));
		}
		const float wv = 1.0 / wi;
		a0 *= wv; a1 *= wv; a2 *= wv;
		i.view = a0.xyz;
		i.normal = float3(a0.w, a1.x, a1.y);
		i.misc = float4(a1.z, a1.w, a2.x, a2.y);
		i.lodbase = a2.z;
		// its depth: the nearer of its two splits' (and the mean's), as the CPU's (r3d_raster.cpp)
		wd = max(wi, split_depth(c, iw, 0, i.pos.xy));
		if (asfloat(quads.Load(at + 12)) > 0) wd = max(wd, split_depth(c, iw, 1, i.pos.xy));
		o.z = NEAR * wd;
	}
#endif
	if (i.misc.w > 0)
		discard;   // facing away
#if FS_LAYER != 0
	// translucent: only in front of the opaque layer
	if (wd <= odepth.Load(int3(int2(i.pos.xy), 0)).r)
		discard;
#endif
	const Draw d = draws.Load<Draw>(i.draw * sizeof(Draw));
	const Vp vp = vps.Load<Vp>(d.vp * sizeof(Vp));
	float4 t = 1;
	if (d.flags & F_TEXTURED) {
		const int page = d.page;
		float lod = -log2(wi * wi * i.lodbase);
		float fl = clamp(lod, 0.0, d.levels);
		if (!(fl == fl)) fl = 0;
		int il = int(fl);
		t = bilinear(d, page, il, i.misc.x, i.misc.y);
		float fr = fl - il;
		if (fr > 0) t = lerp(t, bilinear(d, page, il + 1, i.misc.x, i.misc.y), fr);
		if (d.flip > 0) {   // a flipbook's step faded in: the step before's picture mixed in
			Draw o = d;
			o.tx = d.flip_x;
			o.ty = d.flip_y;
			float4 f = bilinear(o, page, il, i.misc.x, i.misc.y);
			if (fr > 0) f = lerp(f, bilinear(o, page, il + 1, i.misc.x, i.misc.y), fr);
			t = lerp(t, f, d.flip);
		}
		if (d.flags & F_INVERTED) t.rgb = 1 - t.rgb;
		if ((d.flags & F_ALPHA_TEST) && t.a < 32.0 / 255.0)
			discard;
		if (d.flags & F_TEX_ALPHA) {
#if FS_LAYER == 0
			if (t.a < 1.0) discard;
#else
			if (t.a * d.colour.a >= 1.0) discard;
#endif
		} else if (!(d.flags & F_ALPHA_TEST)) {
			t.a = 1;
		}
	}
	float4 c = t * d.colour;
	if (c.a < 1.0 / 32.0)
		discard;
	// spotlight
	float lobe = 0, lobe_fog = 0;
	{
		float gxp = (i.pos.x - gx) / xscale, gyp = i.pos.y / yscale;
		float ex = (gxp - vp.spot_ellipse.x) / vp.spot_ellipse.z, ey = (gyp - vp.spot_ellipse.y) / vp.spot_ellipse.w;
		float ell = max(0.0, 1.0 - (ex * ex + ey * ey));
		const float sz = i.view.z;   // (as the CPU's: Step 1.0's spotlight distances in view space, as New3D's)
		float enable = -sz >= vp.spot_range.x ? 1.0 : 0.0;
		float range = 0;
		if (vp.spot_range.y != 0) {
			float ext = abs(vp.spot_range.y);
			float dd = min(vp.spot_range.x + ext + sz, 0.0);
			float q = dd / (1.0 + ext) - 1.0;
			range = enable / (q * q);
		}
		lobe = range * ell;
		lobe_fog = enable * ell;
	}
	if (d.flags & F_LIGHTING) {
		float sun;
		if (d.flags & F_FIXED) sun = i.misc.z;
		else sun = dot(vp.sun.xyz, i.normal);
		sun = clamp(sun, -1.0, 1.0);
		if (vp.light.y > 0 || c.a < 0.999) sun = max(sun, 0.0);
		float li = min(sun * vp.sun.w + vp.light.x, 1.0);
		float3 l3 = min(li + vp.spot_colour.rgb * lobe, 1.0);   // (the sum up to full: Step 1.0's, as r3d_raster's)
		c.rgb *= l3;
		if (d.flags & F_SPECULAR) {
			float s;
			const float exp_index[4] = { 8, 16, 32, 64 }, mult_index[4] = { 1.6, 1.6, 2.4, 3.2 };
			int shin = clamp(int(d.shininess), 0, 3);
			if (d.flags & F_SMOOTH) {
				s = pow(max(0.0, sun), exp_index[shin]) * mult_index[shin];
			} else {
				float nl = dot(vp.sun.xyz, i.normal);
				float rz = -vp.sun.z + 2.0 * nl * i.normal.z;
				s = max(0.0, rz);
			}
			s *= d.spec_value * vp.sun.w;
			if (d.colour.a < 1.0) c.a = max(c.a, s);
			c.rgb += s;
		}
	}
	c.rgb = min(c.rgb, 1.0);
	float fog = d.fog_intensity * clamp(vp.fog2.x + -i.view.z * vp.fog.a, 0.0, 1.0);
	if (fog > 0) {
		float3 target = vp.fog.rgb * vp.fog2.z + vp.spot_fog_colour.rgb * vp.fog2.y * vp.fog.rgb * lobe_fog;
		c.rgb += (target - c.rgb) * fog;
	}
#if FS_LAYER == 0
	o.base = float4(c.rgb, 1);
	o.t1 = 0;
	o.t2 = 0;
	o.depth = float4(wd, 0, 0, 0);
#else
	o.t = float4(c.rgb, min(c.a, 1.0));
#endif
	return o;
}
#endif

#ifdef VS_QUAD
BIND(0, 1) cbuffer Quad : register(b0, space1)
{
	float4 rect;   // x0, y0, x1, y1 in clip space
};
float4 main(uint id : SV_VertexID) : SV_Position
{
	float2 p = float2((id & 1) ? rect.z : rect.x, (id & 2) ? rect.w : rect.y);
	return float4(p, 0, 1);
}
#endif

#ifdef FS_FOG
BIND(0, 3) cbuffer Fog : register(b0, space3)
{
	float4 colour;      // rgb (times its ambient), a the amount
	float4 spot;        // rgb: the spotlight on fog's colour (times its attenuation and the fog colour); a: on
	float4 ellipse;     // as Vp's
	float4 map;         // gx, xscale, yscale
};
struct FogOut
{
	float4 base : SV_Target0;
	float4 t1 : SV_Target1;
	float4 t2 : SV_Target2;
};
FogOut main(float4 pos : SV_Position)
{
	FogOut o;
	float3 c = colour.rgb;
	if (spot.a > 0) {
		float px = (pos.x - map.x) / map.y, py = pos.y / map.z;
		float ex = (px - ellipse.x) / ellipse.z, ey = (py - ellipse.y) / ellipse.w;
		c += spot.rgb * max(0.0, 1.0 - (ex * ex + ey * ey));
	}
	o.base = float4(c, colour.a);
	o.t1 = 0;
	o.t2 = 0;
	return o;
}
#endif

#ifdef FS_OUT
COMBINED BIND(0, 2) Texture2D<float4> base : register(t0, space2);
COMBINED BIND(0, 2) SamplerState base_s : register(s0, space2);
COMBINED BIND(1, 2) Texture2D<float4> t1 : register(t1, space2);
COMBINED BIND(1, 2) SamplerState t1_s : register(s1, space2);
COMBINED BIND(2, 2) Texture2D<float4> t2 : register(t2, space2);
COMBINED BIND(2, 2) SamplerState t2_s : register(s2, space2);
BIND(0, 3) cbuffer Out : register(b0, space3)
{
	int4 ss;   // x: antialiasing, the layers' pixels each of these is the average of, ss.x by ss.x
};
float4 one(int2 xy)
{
	int3 at = int3(xy, 0);
	float4 p = base.Load(at), q = t1.Load(at), s = t2.Load(at);
	float3 c = p.rgb * p.a;
	float al = p.a;
	float4 tr;
	if (q.a * s.a > 0) {
		float k = (s.a + (1.0 - q.a)) / 2.0;
		tr = float4(lerp(q.rgb, s.rgb, k), 1.0);
	} else {
		tr = q.a > 0 ? q : s;
	}
	if (tr.a > 0) {
		c = tr.rgb * tr.a + c * (1 - tr.a);
		al = tr.a + al * (1 - tr.a);
	}
	return float4(c, al);
}
float4 main(float4 pos : SV_Position) : SV_Target0
{
	const int k = max(ss.x, 1);
	const int2 at = int2(pos.xy) * k;
	float4 sum = 0;
	for (int j = 0; j < k; j++)
		for (int i = 0; i < k; i++) sum += one(at + int2(i, j));
	return sum / float(k * k);
}
#endif

#ifdef FS_COLOUR
// A CRT's colours on today's screen (as Supermodel's CRT colours, from Dan Mons' colour_matrix_adaptations): the
// picture back to linear light by the monitor's gamma (or sRGB's curve), through the matrix from its phosphors and
// white to sRGB's, and out by sRGB's curve.
COMBINED BIND(0, 2) Texture2D<float4> pic : register(t0, space2);
COMBINED BIND(0, 2) SamplerState pic_s : register(s0, space2);
BIND(0, 3) cbuffer Colour : register(b0, space3)
{
	float4 m0, m1, m2;   // the matrix's rows (xyz); m0.w the monitor's gamma, 0 for sRGB's curve
};
struct ColourIn   // (as SDL's GPU renderer's vertex shader gives them: on Direct3D 12 by name, so its names; Vulkan and
                  // Metal by place, as before)
{
#ifdef __spirv__
	float4 colour : COLOR0;
	float2 uv : TEXCOORD0;
#else
	float4 colour : TEXCOORD0;
	float2 uv : TEXCOORD1;
#endif
};
float3 from_srgb(float3 c) { return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4)); }
float3 to_srgb(float3 c) { return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055); }
float4 main(ColourIn i) : SV_Target
{
	float4 p = pic.Sample(pic_s, i.uv);
	float3 c = saturate(p.rgb);
	c = m0.w > 0 ? pow(c, m0.w) : from_srgb(c);
	c = saturate(float3(dot(m0.xyz, c), dot(m1.xyz, c), dot(m2.xyz, c)));
	return float4(to_srgb(c), p.a) * i.colour;
}
#endif
