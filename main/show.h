// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The show's clock work: which shapes are on the screen at a time, where, and in which colour.
// Our own code. What it computes follows msglib (Neuro and Farbrausch, 2005-2008) as its Linux port of 2026 has it,
// so that the pictures are the same; the data file is made by tools/pack.py from the show's own files.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { VERB_COLOR = 1, VERB_ZWRITE = 2, VERB_ZREAD = 4, VERB_ZCLEAR0 = 8, VERB_ZCLEAR1 = 16, VERB_ALPHA = 32, VERB_TEXTURE = 64, VERB_ADD = 128, VERB_SUB = 256, VERB_MUL = 512 };
enum { SEC_ENTITIES, SEC_ORDER, SEC_OPS, SEC_FADERS, SEC_SAMPLES, SEC_GROUPS, SEC_GROUPMESHES, SEC_MESHES, SEC_LOOPS, SEC_POINTS, SEC_TRIANGLES, SEC_VERTICES, SEC_ROUTES, SEC_ROUTEPOINTS, SEC_COUNT };

// The file, little-endian, each section on a multiple of 16 bytes.
typedef struct { char magic[4]; uint32_t version, size; float bpm, background[3], end; struct { uint32_t offset, count; } sec[SEC_COUNT]; } show_file_t;
typedef struct { float delay, focus, life; int32_t parent, group, op, ops, flags; float root[6], anchor[6]; } show_entity_t;  // matrices: rows x, y and the shift
typedef struct { int8_t op, index; int16_t index2; int8_t flags, pad; int16_t fader; float t0, t1, r0[4], r1[4]; } show_op_t;
typedef struct { int8_t type, pad; int16_t fader; uint32_t sample, samples; float a[4], duration; } show_fader_t;
typedef struct { int32_t mesh, meshes; float box[4]; } show_group_t;
typedef struct { float hsla[4], box[4]; uint32_t flat, point, loop, loops, triangle, triangles, vertex, vertices; } show_mesh_t;  // vertices: bit 31 is "a colour for each corner"
typedef struct { float x, y; } show_point_t;
typedef struct { float x, y, u, v; uint32_t argb; } show_vertex_t;
typedef struct { uint32_t point, points; } show_route_t;
typedef struct { float x, y, length; } show_routepoint_t;

typedef struct {
    float hom[9];           // from the shape's x, y, 1 to the picture: X = (x*hom[0] + y*hom[3] + hom[6]) / w, Y with [1] [4] [7], w with [2] [5] [8]
    float color[4];         // red, green, blue, alpha, 0 to 1
    float grow[4];          // position, strength, scale, range of a growing stroke
    const show_mesh_t *mesh;
    uint16_t flags;         // VERB_*
    bool clear;             // the mask is cleared before this one is drawn (then the mesh may be NULL)
} show_draw_t;

typedef struct show show_t;

show_t *show_open(const void *data, uint32_t size, int width, int height);  // data stays in use; NULL if it is not a show file or memory is out
void    show_close(show_t *);
const show_file_t *show_file(const show_t *);
const void *show_section(const show_t *, int sec);
int     show_picture(show_t *, float time, const show_draw_t **draws, uint32_t *background);   // time may only go forward; the count of draws
void    show_rewind(show_t *);
void    show_grid(show_t *, bool on);      // for tests: step at 1/60 s between pictures like the original, where the ends of shapes fall on that grid
void    show_stats(const show_t *, int *alive, int *ops);
