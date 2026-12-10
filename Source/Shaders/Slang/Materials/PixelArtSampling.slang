// Pixel-art sampling (opt-in, StandardMaterialFlagPixelArt / MaterialDesc::PixelArt).
// PixelArtSample: nearest texels at every distance, blending only between mips (the point
// sampler: nearest min/mag, linear mip), with explicit gradients. The minified sampler argument
// is unused there; it is kept so callers can switch to PixelArtSampleSmooth.
// PixelArtSampleSmooth (StandardMaterialFlagPixelArtSmooth / MaterialDesc::PixelArtSmooth):
// nearest texels when magnified, the trilinear anisotropic sampler when minified, chosen from
// the uv derivatives rather than by one sampler's min/mag filters, because D3D12 has no
// anisotropic filter that keeps nearest magnification; every backend looks the same. Softer up
// close on slanted surfaces.
#ifndef SWIM_PIXEL_ART_SAMPLING_SLANG
#define SWIM_PIXEL_ART_SAMPLING_SLANG

// The larger texel footprint of one pixel step: at most 1 means magnified.
float PixelArtFootprint(float2 size, float2 dx, float2 dy)
{
	return max(length(dx * size), length(dy * size));
}

float4 PixelArtSample(Texture2D texture, SamplerState point, SamplerState minified, float2 uv, float2 dx, float2 dy)
{
	return texture.SampleGrad(point, uv, dx, dy);
}

float4 PixelArtSample(Texture2DArray texture, SamplerState point, SamplerState minified, float3 uvLayer, float2 dx, float2 dy)
{
	return texture.SampleGrad(point, uvLayer, dx, dy);
}

float4 PixelArtSampleSmooth(Texture2D texture, SamplerState point, SamplerState minified, float2 uv, float2 dx, float2 dy)
{
	uint width;
	uint height;
	texture.GetDimensions(width, height);
	return PixelArtFootprint(float2(width, height), dx, dy) <= 1.0 ? texture.SampleGrad(point, uv, dx, dy)
																	: texture.SampleGrad(minified, uv, dx, dy);
}

float4 PixelArtSampleSmooth(Texture2DArray texture, SamplerState point, SamplerState minified, float3 uvLayer, float2 dx, float2 dy)
{
	uint width;
	uint height;
	uint layers;
	texture.GetDimensions(width, height, layers);
	return PixelArtFootprint(float2(width, height), dx, dy) <= 1.0 ? texture.SampleGrad(point, uvLayer, dx, dy)
																	: texture.SampleGrad(minified, uvLayer, dx, dy);
}

// Tiled sampling for merged quads: one face spanning several repeats of a tile (a greedy-meshed
// run of identical cells). `tiled` is the unwrapped coordinate in tile units (0..N across N
// repeats); its derivatives are smooth everywhere, so the mip and anisotropy are chosen from
// them, never from the wrapped coordinate, whose derivative jumps at every wrap and would pick
// the smallest mip there (the thin seams along cell borders on flat water or snow).
//
// Array layer per tile (or a texture of its own): use a Repeat sampler and pass the unwrapped
// uv straight through; Repeat wraps per sample, and minified taps wrap into the same tile.
float4 PixelArtSampleTiled(Texture2DArray texture, SamplerState pointRepeat, SamplerState minifiedRepeat, float2 tiled, float layer)
{
	return PixelArtSample(texture, pointRepeat, minifiedRepeat, float3(tiled, layer), ddx(tiled), ddy(tiled));
}

float4 PixelArtSampleTiled(Texture2D texture, SamplerState pointRepeat, SamplerState minifiedRepeat, float2 tiled)
{
	return PixelArtSample(texture, pointRepeat, minifiedRepeat, tiled, ddx(tiled), ddy(tiled));
}

// Atlas tile (rectangle `tileOffset`, `tileSize` in atlas uv): the coordinate is wrapped into the
// tile with frac, the gradients come from the unwrapped one scaled to the tile. Minified taps
// can still reach neighbouring tiles at the coarse mips; keep atlas tiles padded, or limit the
// mip count to log2(tile size), or prefer an array. Call from uniform control flow (ddx/ddy).
float4 PixelArtSampleAtlasTile(Texture2D atlas, SamplerState point, SamplerState minified, float2 tiled, float2 tileOffset, float2 tileSize)
{
	const float2 dx = ddx(tiled) * tileSize;
	const float2 dy = ddy(tiled) * tileSize;
	return PixelArtSample(atlas, point, minified, tileOffset + frac(tiled) * tileSize, dx, dy);
}

#endif
