// rockybridge.h -- the Earth, through Rocky, behind a plain C interface.
//
// Rocky (github.com/pelicanmapping/rocky, checked out at C:/Users/mrwbh/rocky)
// is the geospatial half of this engine's terrain: it opens a MAP -- a JSON
// list of elevation and imagery layers (TMS, WMTS, GeoTIFF/VRT through GDAL,
// MBTiles...) -- and answers "how high is the ground here" and "what colour is
// it" for any point, in any projection PROJ knows, at a chosen resolution.
//
// THIS HEADER IS THE WHOLE CONTRACT, and it is C on purpose. Rocky drags in
// GDAL, PROJ, glm, spdlog and the rest; none of that may reach the engine's
// translation units, and nothing here should care which compiler or C++
// library built the other side. The engine (or tools/rocky2vb) loads
// rockybridge.dll and calls these.
//
// THE GROUND IS A LOCAL PLANE. Every grid below is laid out on a transverse
// Mercator centred on (lat0, lon0): x metres EAST, z metres SOUTH of that
// point -- the engine's own axes (world +z runs south). Within a few tens of
// kilometres of the centre a metre on this plane is a metre on the ground to
// better than one part in ten thousand, which is what a 10 cm voxel needs and
// what a lat/lon grid (stretched by 1/cos(lat)) never gives.
//
// LAYERS STACK. The map's elevation layers are asked TOP FIRST (last in the
// JSON first) and each sample takes the first layer with data there, so a
// 0.5 m survey laid over a 90 m global base wins where it exists and the base
// fills in everywhere else. Imagery stacks the same way.
#pragma once
#include <stdint.h>

#ifdef _WIN32
#  ifdef ROCKYBRIDGE_BUILD
#    define RB_API __declspec(dllexport)
#  else
#    define RB_API __declspec(dllimport)
#  endif
#else
#  define RB_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rb_map rb_map;

// Open a Rocky map file (*.map.json). Returns NULL on failure with the reason
// in err. Layers that fail to open are skipped and reported, not fatal.
RB_API rb_map *rb_open(const char *map_json_path, char *err, int err_len);
RB_API void rb_close(rb_map *m);

// How many elevation / imagery layers opened.
RB_API void rb_layers(const rb_map *m, int *elevation, int *imagery);

// Name of layer i of the given kind (0 elevation, 1 imagery), or "".
RB_API const char *rb_layer_name(const rb_map *m, int kind, int i);

// HEIGHTS, metres above the layer's vertical datum (sea level for the usual
// sources), on the local plane: sample (i, j) is at x = x0 + i*step,
// z = z0 + j*step. out holds nx*nz floats, row j first. A sample no layer
// covers is NaN. Returns how many samples got a height.
RB_API int64_t rb_heights(rb_map *m, double lat0, double lon0, double x0, double z0,
                          int nx, int nz, double step, float *out);

// COLOURS on the same grid: out holds nx*nz*3 bytes, sRGB. A sample no
// imagery covers is 0,0,0. Returns how many samples got a colour.
RB_API int64_t rb_colours(rb_map *m, double lat0, double lon0, double x0, double z0,
                          int nx, int nz, double step, uint8_t *out);

// Where a point of the local plane is on the Earth (degrees).
RB_API int rb_to_lonlat(double lat0, double lon0, double x, double z, double *lon, double *lat);

#ifdef __cplusplus
}
#endif
