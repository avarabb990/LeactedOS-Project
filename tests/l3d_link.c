#include "../sdk/leacted3d.h"
static struct l3d g; static uint32_t c[64*64], d[64*64];
void probe(void){ l3d_init(&g,c,d,64,64); l3d_clear(&g,0); l3d_camera(&g,0,0,0,0,0,90); l3d_vert a={0,0,2000,0,0},b={1000,0,2000,0,0},e={0,1000,2000,0,0}; l3d_flags(&g,L3D_TEX|L3D_FOG); l3d_tri(&g,&a,&b,&e); l3d_fog(&g,0,2,9);}
