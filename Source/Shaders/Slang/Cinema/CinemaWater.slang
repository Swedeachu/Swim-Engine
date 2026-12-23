// Cinema's liquid: a moving-least-squares material point solver for weakly compressible water
// (one pass per CINEMA_PASS), and the surface around its particles as an indexed mesh (naive
// surface nets on a density field twice as fine as the solver's grid).
// Units inside the solver: one cell, one substep, one particle's mass.

struct WaterParams
{
	uint3 Grid;		   // Solver nodes.
	uint Particles;
	float3 Origin;	   // World position of node 0.
	float Cell;		   // Metres.
	float3 Gravity;	   // Cells per substep^2.
	float RestDensity; // Particles per cell.
	float SoundSquared;
	float Viscosity;
	float Speed;	   // Metres a second per (cell per substep).
	float SubstepTime; // Seconds.
	uint3 Field;	   // Surface nodes.
	float Threshold;   // Of the rest density.
	float Curb;		   // Height (cells) of the lip that holds the pool at the open sides.
	uint WallNode;	   // Nodes below this on x (never), y and z are solid.
	uint VertexLimit;
	uint IndexLimit;
	float Tilt;		   // Fall of the wall's friction.
	float Clock;	   // Seconds since the shot began.
	float2 Padding;
};

StructuredBuffer<WaterParams> Params;

static const uint SolidFloor = 2;
static const float MassScale = 65536.0;
static const float MomentumScale = 1048576.0;

static const float LonelyDensity = 3.0; // Fewer neighbours than this a cell: a drop on its own.

static const float StateLive = 0.0;
static const float StateArriving = 1.0;
static const float StateGone = 2.0;

uint NodeIndex(uint3 node, uint3 size)
{
	return node.x + size.x * (node.y + size.y * node.z);
}

void Weights(float3 position, out int3 base, out float3 weights[3])
{
	base = int3(floor(position - 0.5));
	const float3 f = position - float3(base);
	weights[0] = 0.5 * (1.5 - f) * (1.5 - f);
	weights[1] = 0.75 - (f - 1.0) * (f - 1.0);
	weights[2] = 0.5 * (f - 0.5) * (f - 0.5);
}

struct Particle
{
	float3 Position; // Cells from node 0.
	float Aeration;
	float3 Velocity; // Cells per substep.
	float State;
	float3 C0;
	float Density;
	float3 C1;
	float Pad1;
	float3 C2;
	float Pad2;
};

#if CINEMA_PASS == 0 // Clear the grid.
RWStructuredBuffer<int> GridSum;

[numthreads(256, 1, 1)] void computeMain(uint3 id: SV_DispatchThreadID, uint3 group: SV_GroupID, uint lane: SV_GroupIndex)
{
	const WaterParams p = Params[0];
	const uint index = (group.y * 65535u + group.x) * 256u + lane;
	if (index < p.Grid.x * p.Grid.y * p.Grid.z * 4u)
	{
		GridSum[index] = 0;
	}
}

#elif CINEMA_PASS == 1 // Mass to the grid.
StructuredBuffer<Particle> Particles;
RWStructuredBuffer<int> GridSum;

[numthreads(256, 1, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (id.x >= p.Particles || Particles[id.x].State != StateLive)
	{
		return;
	}
	int3 base;
	float3 w[3];
	Weights(Particles[id.x].Position, base, w);
	for (int i = 0; i < 27; ++i)
	{
		const int3 o = int3(i % 3, (i / 3) % 3, i / 9);
		const float weight = w[o.x].x * w[o.y].y * w[o.z].z;
		InterlockedAdd(GridSum[NodeIndex(uint3(base + o), p.Grid) * 4u + 3u], int(weight * MassScale + 0.5));
	}
}

#elif CINEMA_PASS == 2 // Momentum and pressure to the grid.
RWStructuredBuffer<Particle> Particles;
RWStructuredBuffer<int> GridSum;

[numthreads(256, 1, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (id.x >= p.Particles)
	{
		return;
	}
	const Particle a = Particles[id.x];
	if (a.State != StateLive)
	{
		return;
	}
	int3 base;
	float3 w[3];
	Weights(a.Position, base, w);
	float density = 0.0;
	int i;
	for (i = 0; i < 27; ++i)
	{
		const int3 o = int3(i % 3, (i / 3) % 3, i / 9);
		density += w[o.x].x * w[o.y].y * w[o.z].z * float(GridSum[NodeIndex(uint3(base + o), p.Grid) * 4u + 3u]) / MassScale;
	}
	Particles[id.x].Density = density;
	const float ratio = density / p.RestDensity;
	const float stiffness = p.SoundSquared * p.RestDensity / 7.0;
	const float r2 = ratio * ratio;
	const float pressure = clamp(stiffness * (r2 * r2 * r2 * ratio - 1.0), 0.0, 40.0 * stiffness);
	const float3x3 c = float3x3(a.C0, a.C1, a.C2);
	float3x3 stress = p.Viscosity * p.RestDensity * (c + transpose(c));
	stress[0][0] -= pressure;
	stress[1][1] -= pressure;
	stress[2][2] -= pressure;
	const float volume = 1.0 / max(density, 0.3 * p.RestDensity);
	const float3x3 affine = c - stress * (4.0 * volume);
	for (i = 0; i < 27; ++i)
	{
		const int3 o = int3(i % 3, (i / 3) % 3, i / 9);
		const float weight = w[o.x].x * w[o.y].y * w[o.z].z;
		const float3 offset = float3(base + o) - a.Position;
		const float3 momentum = weight * (a.Velocity + mul(affine, offset));
		const int3 fixedMomentum = int3(round(momentum * MomentumScale));
		const uint node = NodeIndex(uint3(base + o), p.Grid) * 4u;
		InterlockedAdd(GridSum[node], fixedMomentum.x);
		InterlockedAdd(GridSum[node + 1u], fixedMomentum.y);
		InterlockedAdd(GridSum[node + 2u], fixedMomentum.z);
	}
}

#elif CINEMA_PASS == 3 // Grid velocities, gravity and the solid sides.
StructuredBuffer<int> GridSum;
StructuredBuffer<float> GridDrag;
RWStructuredBuffer<float4> GridVelocity;

[numthreads(8, 8, 4)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (any(id >= p.Grid))
	{
		return;
	}
	const uint index = NodeIndex(id, p.Grid);
	const float mass = float(GridSum[index * 4u + 3u]) / MassScale;
	if (mass <= 1e-4)
	{
		GridVelocity[index] = 0.0;
		return;
	}
	float3 v = float3(GridSum[index * 4u], GridSum[index * 4u + 1u], GridSum[index * 4u + 2u]) / (MomentumScale * mass);
	v += p.Gravity;
	v *= 1.0 - GridDrag[index];
	if (id.z <= SolidFloor)
	{
		v.z = max(v.z, 0.0);
		v.xy *= 0.995; // The rough wall holds a thin film back.
	}
	if (id.y <= SolidFloor)
	{
		v.y = max(v.y, 0.0);
		v.xz *= 0.998;
	}
	const bool low = float(id.y) < p.Curb + float(SolidFloor);
	if (low && id.x + 3u >= p.Grid.x)
	{
		v.x = min(v.x, 0.0);
	}
	if (low && id.z + 3u >= p.Grid.z)
	{
		v.z = min(v.z, 0.0);
	}
	const float speed = length(v);
	if (speed > 0.9)
	{
		v *= 0.9 / speed;
	}
	GridVelocity[index] = float4(v, mass);
}

#elif CINEMA_PASS == 4 // Back to the particles, and move them.
RWStructuredBuffer<Particle> Particles;
StructuredBuffer<float4> GridVelocity;
StructuredBuffer<float> GridDrag;

[numthreads(256, 1, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (id.x >= p.Particles)
	{
		return;
	}
	Particle a = Particles[id.x];
	if (a.State == StateGone)
	{
		return;
	}
	if (a.State == StateArriving)
	{
		a.Position += a.Velocity;
		if (all(a.Position > 4.0) && all(a.Position < float3(p.Grid) - 5.0))
		{
			a.State = StateLive;
		}
		Particles[id.x] = a;
		return;
	}
	int3 base;
	float3 w[3];
	Weights(a.Position, base, w);
	float3 v = 0.0;
	float3x3 b = 0.0;
	for (int i = 0; i < 27; ++i)
	{
		const int3 o = int3(i % 3, (i / 3) % 3, i / 9);
		const float weight = w[o.x].x * w[o.y].y * w[o.z].z;
		const float3 nodeVelocity = GridVelocity[NodeIndex(uint3(base + o), p.Grid)].xyz;
		const float3 offset = float3(base + o) - a.Position;
		v += weight * nodeVelocity;
		const float3 wv = weight * nodeVelocity;
		b[0] += wv.x * offset;
		b[1] += wv.y * offset;
		b[2] += wv.z * offset;
	}
	b *= 4.0;
	// Spray flies on its own: carried by the grid it would gather into strings.
	const float solid = GridDrag[NodeIndex(uint3(a.Position + 0.5), p.Grid)];
	const float together = max(smoothstep(0.16, 0.50, a.Density / p.RestDensity), step(0.5, solid));
	v = lerp(a.Velocity + p.Gravity, v, together);
	b *= together;
	// Air mixes in where the water is sheared or thrown hard, and rises out again.
	const float change = length(v - a.Velocity) * p.Speed;
	const float shear = (length(b[0]) + length(b[1]) + length(b[2])) / p.SubstepTime;
	a.Aeration += saturate(change * 0.30 - 0.12) * 0.22 + p.SubstepTime * 5.0 * saturate(shear / 130.0 - 0.40);
	a.Aeration = saturate(a.Aeration * exp(-p.SubstepTime / 0.55));
	a.Velocity = v;
	a.C0 = b[0];
	a.C1 = b[1];
	a.C2 = b[2];
	a.Position += v;
	const float low = float(SolidFloor) + 0.05;
	if (a.Position.y < low)
	{
		a.Velocity = float3(v.x * 0.7, max(v.y, -v.y * 0.12), v.z * 0.7);
	}
	if (a.Position.z < low)
	{
		a.Velocity = float3(v.xy * 0.7, max(v.z, 0.0));
	}
	a.Position.yz = max(a.Position.yz, low);
	if (any(a.Position < 2.0) || any(a.Position > float3(p.Grid) - 3.0))
	{
		a.State = StateGone;
	}
	Particles[id.x] = a;
}

#elif CINEMA_PASS == 5 // What the renderer keeps of the particles: two words of position, one of motion.
StructuredBuffer<Particle> Particles;
RWStructuredBuffer<uint> Snapshot;

[numthreads(256, 1, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (id.x >= p.Particles)
	{
		return;
	}
	const Particle a = Particles[id.x];
	const uint at = id.x * 4u;
	if (a.State != StateLive)
	{
		Snapshot[at] = Snapshot[at + 1u] = Snapshot[at + 2u] = Snapshot[at + 3u] = 0xffffffffu;
		return;
	}
	const uint3 q = uint3(saturate(a.Position / 1024.0) * 2097151.0); // 21 bits an axis.
	Snapshot[at] = q.x | (q.y << 21);
	Snapshot[at + 1u] = (q.y >> 11) | (q.z << 10);
	const uint3 v = uint3(clamp(a.Velocity * 1000.0 + 1024.0, 0.0, 2047.0)); // Up to 1.02 cells a substep.
	Snapshot[at + 2u] = v.x | (v.y << 11) | ((v.z >> 1) << 22);
	Snapshot[at + 3u] = uint(a.Aeration * smoothstep(0.35, 0.85, a.Density / p.RestDensity) * 65535.0) | (uint(saturate(a.Density / p.RestDensity * 0.5) * 65535.0) << 16);
}

#elif CINEMA_PASS == 6 // Clear the density field.
RWStructuredBuffer<uint> FieldSum;

[numthreads(256, 1, 1)] void computeMain(uint3 group: SV_GroupID, uint lane: SV_GroupIndex)
{
	const WaterParams p = Params[0];
	const uint index = (group.y * 65535u + group.x) * 256u + lane;
	if (index < p.Field.x * p.Field.y * p.Field.z * 2u)
	{
		FieldSum[index] = 0u;
	}
}

#elif CINEMA_PASS == 7 // Particles into the density field, moved by Push.x substeps.
StructuredBuffer<uint> Snapshot;
RWStructuredBuffer<uint> FieldSum;
[[vk::push_constant]] ConstantBuffer<float4> Push;

[numthreads(256, 1, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (id.x >= p.Particles)
	{
		return;
	}
	const uint at = id.x * 4u;
	const uint a = Snapshot[at];
	const uint b = Snapshot[at + 1u];
	if (a == 0xffffffffu && b == 0xffffffffu)
	{
		return;
	}
	const uint3 q = uint3(a & 0x1fffffu, ((a >> 21) | (b << 11)) & 0x1fffffu, (b >> 10) & 0x1fffffu);
	const uint m = Snapshot[at + 2u];
	const float3 velocity = (float3(m & 2047u, (m >> 11) & 2047u, ((m >> 22) & 1023u) * 2u) - 1023.5) / 1000.0;
	float3 position = float3(q) / 2097151.0 * 1024.0 + velocity * Push.x;
	position.yz = max(position.yz, float(SolidFloor));
	position *= 2.0;
	if (float(Snapshot[at + 3u] >> 16) / 65535.0 * 2.0 * p.RestDensity < LonelyDensity)
	{
		return; // Spray (CINEMA_PASS 12).
	}
	const float aeration = float(Snapshot[at + 3u] & 0xffffu) / 65535.0;
	int3 base;
	float3 w[3];
	Weights(position, base, w);
	if (any(base < 0) || any(base + 3 > int3(p.Field)))
	{
		return;
	}
	for (int i = 0; i < 27; ++i)
	{
		const int3 o = int3(i % 3, (i / 3) % 3, i / 9);
		const float weight = w[o.x].x * w[o.y].y * w[o.z].z;
		const uint node = NodeIndex(uint3(base + o), p.Field) * 2u;
		InterlockedAdd(FieldSum[node], uint(weight * 65536.0));
		InterlockedAdd(FieldSum[node + 1u], uint(weight * aeration * 65536.0));
	}
}

#elif CINEMA_PASS == 8 // Smooth the field along one axis (Push.x), reading solid nodes from the water beside them.
StructuredBuffer<uint> FieldSum;
RWStructuredBuffer<float2> FieldA;
RWStructuredBuffer<float2> FieldB;
[[vk::push_constant]] ConstantBuffer<uint4> Push;

float2 Source(int3 at, uint3 size)
{
	at = clamp(at, 0, int3(size) - 1);
	if (Push.y == 0u)
	{
		at.yz = max(at.yz, int(SolidFloor * 2u + 1u));
		const uint node = NodeIndex(uint3(at), size) * 2u;
		return float2(FieldSum[node], FieldSum[node + 1u]) / 65536.0;
	}
	return Push.y == 1u ? FieldA[NodeIndex(uint3(at), size)] : FieldB[NodeIndex(uint3(at), size)];
}

[numthreads(8, 8, 4)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (any(id >= p.Field))
	{
		return;
	}
	int3 step = 0;
	step[Push.x] = 1;
	const int3 at = int3(id);
	const float2 value = Source(at, p.Field) * 0.375 + (Source(at - step, p.Field) + Source(at + step, p.Field)) * 0.25 +
						 (Source(at - step * 2, p.Field) + Source(at + step * 2, p.Field)) * 0.0625;
	const uint index = NodeIndex(id, p.Field);
	if (Push.y == 1u)
	{
		FieldB[index] = value;
	}
	else
	{
		FieldA[index] = value;
	}
}

#elif CINEMA_PASS == 9 // One vertex in every cell the surface passes through.
StructuredBuffer<float2> FieldA;
RWStructuredBuffer<uint> CellVertex;
RWStructuredBuffer<uint4> WaterVertices;
RWStructuredBuffer<uint> MeshCounts;

float Value(int3 at, WaterParams p)
{
	at = clamp(at, 0, int3(p.Field) - 1);
	return FieldA[NodeIndex(uint3(at), p.Field)].x;
}

float3 Gradient(int3 at, WaterParams p)
{
	return float3(Value(at + int3(1, 0, 0), p) - Value(at - int3(1, 0, 0), p), Value(at + int3(0, 1, 0), p) - Value(at - int3(0, 1, 0), p),
		Value(at + int3(0, 0, 1), p) - Value(at - int3(0, 0, 1), p));
}

[numthreads(8, 8, 4)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (any(id >= p.Field))
	{
		return;
	}
	const uint index = NodeIndex(id, p.Field);
	CellVertex[index] = 0xffffffffu;
	if (any(id + 1u >= p.Field))
	{
		return;
	}
	const float level = p.Threshold * p.RestDensity * 0.125;
	float corner[8];
	uint mask = 0u;
	uint i;
	for (i = 0; i < 8u; ++i)
	{
		corner[i] = FieldA[NodeIndex(id + uint3(i & 1u, (i >> 1) & 1u, i >> 2), p.Field)].x - level;
		mask |= corner[i] > 0.0 ? 1u << i : 0u;
	}
	if (mask == 0u || mask == 255u)
	{
		return;
	}
	float3 sum = 0.0;
	float count = 0.0;
	for (i = 0; i < 8u; ++i)
	{
		for (uint axis = 0; axis < 3u; ++axis)
		{
			const uint j = i | (1u << axis);
			if (j != i && ((mask >> i) & 1u) != ((mask >> j) & 1u))
			{
				float3 at = float3(i & 1u, (i >> 1) & 1u, i >> 2);
				at[axis] += corner[i] / (corner[i] - corner[j]);
				sum += at;
				count += 1.0;
			}
		}
	}
	const float3 local = sum / count;
	float3 gradient = 0.0;
	float2 field = 0.0;
	for (i = 0; i < 8u; ++i)
	{
		const uint3 o = uint3(i & 1u, (i >> 1) & 1u, i >> 2);
		const float3 f = select(o == 1u, local, 1.0 - local);
		gradient += f.x * f.y * f.z * Gradient(int3(id + o), p);
		field += f.x * f.y * f.z * FieldA[NodeIndex(id + o, p.Field)];
	}
	uint vertex;
	InterlockedAdd(MeshCounts[0], 1u, vertex);
	if (vertex >= p.VertexLimit)
	{
		return;
	}
	const float3 n = -gradient / max(length(gradient), 1e-9);
	float2 oct = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
	if (n.z < 0.0)
	{
		oct = (1.0 - abs(oct.yx)) * select(oct >= 0.0, 1.0, -1.0);
	}
	const uint2 q = uint2(round((oct * 0.5 + 0.5) * 4095.0));
	const float foam = field.y / max(field.x, 1e-5);
	const float3 world = p.Origin + (float3(id) + local) * (p.Cell * 0.5);
	WaterVertices[vertex] = uint4(asuint(world), q.x | (q.y << 12) | (uint(saturate(foam) * 255.0) << 24));
	CellVertex[index] = vertex;
}

#elif CINEMA_PASS == 10 // Two triangles for every grid edge the surface crosses.
StructuredBuffer<float2> FieldA;
StructuredBuffer<uint> CellVertex;
RWStructuredBuffer<uint> WaterIndices;
RWStructuredBuffer<uint> MeshCounts;

[numthreads(8, 8, 4)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (any(id < 1u) || any(id + 1u >= p.Field))
	{
		return;
	}
	const float level = p.Threshold * p.RestDensity * 0.125;
	const bool inside = FieldA[NodeIndex(id, p.Field)].x > level;
	for (uint axis = 0; axis < 3u; ++axis)
	{
		uint3 step = 0;
		step[axis] = 1;
		const bool other = FieldA[NodeIndex(id + step, p.Field)].x > level;
		if (inside == other)
		{
			continue;
		}
		uint3 u = 0;
		uint3 v = 0;
		u[(axis + 1u) % 3u] = 1;
		v[(axis + 2u) % 3u] = 1;
		const uint a = CellVertex[NodeIndex(id - u - v, p.Field)];
		const uint b = CellVertex[NodeIndex(id - v, p.Field)];
		const uint c = CellVertex[NodeIndex(id, p.Field)];
		const uint d = CellVertex[NodeIndex(id - u, p.Field)];
		if (max(max(a, b), max(c, d)) >= p.VertexLimit)
		{
			continue;
		}
		uint at;
		InterlockedAdd(MeshCounts[1], 6u, at);
		if (at + 6u > p.IndexLimit)
		{
			return;
		}
		// Counter-clockwise from the air.
		WaterIndices[at] = a;
		WaterIndices[at + 1u] = inside ? b : d;
		WaterIndices[at + 2u] = c;
		WaterIndices[at + 3u] = a;
		WaterIndices[at + 4u] = c;
		WaterIndices[at + 5u] = inside ? d : b;
	}
}

#elif CINEMA_PASS == 12 // Drops on their own, drawn out along their flight.
StructuredBuffer<uint> Snapshot;
RWStructuredBuffer<uint4> WaterVertices;
RWStructuredBuffer<uint> WaterIndices;
RWStructuredBuffer<uint> MeshCounts;
[[vk::push_constant]] ConstantBuffer<float4> Push; // x: substeps since the snapshot.

uint PackNormal(float3 n)
{
	float2 oct = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
	if (n.z < 0.0)
	{
		oct = (1.0 - abs(oct.yx)) * select(oct >= 0.0, 1.0, -1.0);
	}
	const uint2 q = uint2(round((oct * 0.5 + 0.5) * 4095.0));
	return q.x | (q.y << 12);
}

[numthreads(256, 1, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	if (id.x >= p.Particles)
	{
		return;
	}
	const uint at = id.x * 4u;
	const uint a = Snapshot[at];
	const uint b = Snapshot[at + 1u];
	if ((a == 0xffffffffu && b == 0xffffffffu) || float(Snapshot[at + 3u] >> 16) / 65535.0 * 2.0 * p.RestDensity >= LonelyDensity)
	{
		return;
	}
	const uint3 q = uint3(a & 0x1fffffu, ((a >> 21) | (b << 11)) & 0x1fffffu, (b >> 10) & 0x1fffffu);
	const uint m = Snapshot[at + 2u];
	const float3 velocity = (float3(m & 2047u, (m >> 11) & 2047u, ((m >> 22) & 1023u) * 2u) - 1023.5) / 1000.0;
	const float3 position = float3(q) / 2097151.0 * 1024.0 + velocity * Push.x;
	const float3 world = p.Origin + position * p.Cell;
	// Many small, few large; the same drop keeps its size.
	uint h = id.x * 747796405u + 2891336453u;
	h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
	const float pick = float((h >> 22u) ^ h) * 2.3283064e-10;
	const float radius = p.Cell * lerp(0.07, 0.27, pick * pick * pick);
	if (world.y < radius || world.z < radius)
	{
		return;
	}
	const float speed = length(velocity) * p.Speed;
	const float3 along = speed > 0.05 ? normalize(velocity) : float3(0, 1, 0);
	const float3 side = normalize(cross(abs(along.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0), along));
	const float3 up = cross(along, side);
	const float stretch = 1.0 + min(speed * 0.10, 0.9);
	uint vertex;
	uint index;
	InterlockedAdd(MeshCounts[0], 14u, vertex);
	InterlockedAdd(MeshCounts[1], 72u, index);
	if (vertex + 14u > p.VertexLimit || index + 72u > p.IndexLimit)
	{
		return;
	}
	// Two poles and two rings of six.
	for (uint i = 0; i < 14u; ++i)
	{
		const float ring = i < 6u ? -0.5 : 0.5;
		const float turn = float(i % 6u) * 1.0471976 + (i < 6u ? 0.0 : 0.5235988);
		const float3 n = i < 12u ? side * (cos(turn) * 0.8660254) + up * (sin(turn) * 0.8660254) + along * ring : along * (i == 12u ? -1.0 : 1.0);
		const float lengthwise = dot(n, along);
		const float3 reach = (n - along * lengthwise) * (radius / sqrt(stretch)) + along * (lengthwise * radius * stretch);
		const float3 normal = normalize((n - along * lengthwise) * sqrt(stretch) + along * (lengthwise / stretch));
		WaterVertices[vertex + i] = uint4(asuint(world + reach), PackNormal(normal));
	}
	for (uint k = 0; k < 6u; ++k)
	{
		const uint n0 = vertex + k;
		const uint n1 = vertex + (k + 1u) % 6u;
		const uint f0 = vertex + 6u + k;
		const uint f1 = vertex + 6u + (k + 1u) % 6u;
		const uint o = index + k * 12u;
		WaterIndices[o] = vertex + 12u;
		WaterIndices[o + 1u] = n1;
		WaterIndices[o + 2u] = n0;
		WaterIndices[o + 3u] = n0;
		WaterIndices[o + 4u] = n1;
		WaterIndices[o + 5u] = f0;
		WaterIndices[o + 6u] = n1;
		WaterIndices[o + 7u] = f1;
		WaterIndices[o + 8u] = f0;
		WaterIndices[o + 9u] = vertex + 13u;
		WaterIndices[o + 10u] = f0;
		WaterIndices[o + 11u] = f1;
	}
}

#elif CINEMA_PASS == 11 // Where water has touched the wall (first half) and the floor (second half).
StructuredBuffer<float4> GridVelocity;
RWStructuredBuffer<float> Wet;
[[vk::push_constant]] ConstantBuffer<float4> Push; // x: seconds since the last call.

[numthreads(8, 8, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const WaterParams p = Params[0];
	const uint wall = p.Grid.x * p.Grid.y;
	if (id.x < p.Grid.x && id.y < p.Grid.y)
	{
		const uint index = id.x + p.Grid.x * id.y;
		float mass = 0.0;
		for (uint z = SolidFloor; z < SolidFloor + 3u; ++z)
		{
			mass = max(mass, GridVelocity[NodeIndex(uint3(id.xy, z), p.Grid)].w);
		}
		Wet[index] = max(Wet[index] * exp(-Push.x / 14.0), saturate(mass / p.RestDensity * 6.0));
	}
	if (id.x < p.Grid.x && id.y < p.Grid.z)
	{
		const uint index = wall + id.x + p.Grid.x * id.y;
		float mass = 0.0;
		for (uint y = SolidFloor; y < SolidFloor + 3u; ++y)
		{
			mass = max(mass, GridVelocity[NodeIndex(uint3(id.x, y, id.y), p.Grid)].w);
		}
		Wet[index] = max(Wet[index], saturate(mass / p.RestDensity * 6.0));
	}
}
#endif
