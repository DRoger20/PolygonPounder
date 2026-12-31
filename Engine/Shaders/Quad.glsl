// The corner of a quad, from (0, 0) to (1, 1), that one of the six vertices of its two triangles is at. A strip of four
// would do too, but Metal cannot turn off primitive restart for strips, and MoltenVK logs an error for each such pipeline.
vec2 GetQuadCorner(int Vertex)
{
	const int Corner = Vertex < 3 ? Vertex : 6 - Vertex;
	return vec2(Corner & 1, Corner >> 1);
}
