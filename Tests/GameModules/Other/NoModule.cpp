// A library that is no game module.

#if defined(_WIN32)
extern "C" __declspec(dllexport) int PolygonPounderNothing()
#else
extern "C" __attribute__((visibility("default"))) int PolygonPounderNothing()
#endif
{
	return 0;
}
