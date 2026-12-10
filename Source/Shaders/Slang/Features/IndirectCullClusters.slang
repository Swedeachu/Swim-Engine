// The vertex side of an IndirectCullBatch cluster list (IndirectCullGroup::ClusterVertices):
// the whole list is one draw of ClusterVertices vertices per instance, one instance per
// cluster. Bind the list's buffer (IndirectCullList::Arguments) as a StructuredBuffer<uint4>
// and pass IndirectCullList::ClusterBase (in the feature's constants):
//
//   uint vertex, instance;
//   if (!CullClusterVertex(Clusters, Constants.ClusterBase, vertexId, instanceId, vertex, instance))
//   {
//       return CullClusterDiscard(); // Past the cluster's end: a degenerate triangle.
//   }
//   ... fetch vertex `vertex` of the item's draw, whose first instance was `instance` ...
//
// vertexId and instanceId are the draw's own indices (SV_VertexID / SV_InstanceID; the
// list's draw starts at vertex 0 and instance 0). Cluster sizes are a multiple of 3, so a
// triangle is either wholly inside a cluster or wholly past its end.

#pragma once

// A cluster: (vertex count, 1, first vertex, first instance) of the item it slices.
bool CullClusterVertex(StructuredBuffer<uint4> clusters, uint clusterBase, uint vertexId, uint instanceId, out uint vertex, out uint instance)
{
	const uint4 cluster = clusters[clusterBase + instanceId];
	vertex = cluster.z + vertexId;
	instance = cluster.w;
	return vertexId < cluster.x;
}

// A clip position every vertex of a padding triangle shares: zero area, never rasterised.
float4 CullClusterDiscard()
{
	return float4(0.0, 0.0, 0.0, 1.0);
}
