/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "a380x_efis_nd.h"

/* The airport that decides the pressure unit at start: the nearest one with an ICAO code, and only once it is certain. */
static void airports(EfisNdData *d, int scanning, int count, const char *const *id)
{
    memset(d,0,sizeof(*d));
    d->nav_scanning=scanning; d->nav_count[0]=count;
    for(int i=0;i<count;++i) {
        snprintf(d->nav[0][i].id,sizeof(d->nav[0][i].id),"%s",id[i]);
        d->nav[0][i].distance_nm=1.0f+10.0f*(float)i;
    }
}
static void test_nearest_icao(void)
{
    static EfisNdData d;
    char icao[5]="";
    airports(&d,1,2,(const char *const[]){"KJFK","KLGA"});
    assert(efis_nd_nearest_icao(&d,27,icao)==1 && !strcmp(icao,"KJFK"));      /* the first one is the nearest from the start */
    airports(&d,1,3,(const char *const[]){"6N5","KLGA","KJFK"});
    assert(efis_nd_nearest_icao(&d,27,icao)==-1);                              /* a nearer airport may still come */
    airports(&d,0,3,(const char *const[]){"6N5","KLGA","KJFK"});
    assert(efis_nd_nearest_icao(&d,27,icao)==1 && !strcmp(icao,"KLGA"));
    airports(&d,0,4,(const char *const[]){"XLF0012","Lf1","LF12","EGLL"});
    assert(efis_nd_nearest_icao(&d,27,icao)==0);                               /* EGLL is 31 NM away */
    assert(efis_nd_nearest_icao(&d,40,icao)==1 && !strcmp(icao,"EGLL"));
    airports(&d,1,0,NULL); assert(efis_nd_nearest_icao(&d,27,icao)==-1);
    airports(&d,0,0,NULL); assert(efis_nd_nearest_icao(&d,27,icao)==0);        /* over the ocean */
}

int main(void)
{
    float x,y;
    test_nearest_icao();
    assert(efis_nd_project(0,0,1,0,0,&x,&y));
    assert(fabsf(x)<.001f && fabsf(y-60.04046f)<.01f);
    assert(efis_nd_project(0,0,0,1,90,&x,&y));
    assert(fabsf(x)<.001f && fabsf(y-60.04046f)<.01f);
    assert(efis_nd_project(0,179.9,0,-179.9,0,&x,&y));
    assert(fabsf(x-12.00809f)<.01f && fabsf(y)<.001f);
    assert(efis_nd_project(89,0,89,90,0,&x,&y));
    assert(isfinite(x) && isfinite(y) && hypotf(x,y)<86);
    assert(!efis_nd_project(NAN,0,0,0,0,&x,&y));
    assert(!efis_nd_project(0,0,91,0,0,&x,&y));
    assert(efis_nd_in_map(0,0,96,1));
    assert(efis_nd_in_map(70,70,100,1));
    assert(!efis_nd_in_map(80,60,100,1)); /* 53deg outside100degARC */
    assert(!efis_nd_in_map(0,-20,100,1));
    assert(efis_nd_in_map(0,-20,100,0));
    assert(!efis_nd_in_map(0,101,100,0));
    assert(!efis_nd_in_map(NAN,0,100,0));
    puts("EFIS ND projection/100-degree clipping/nearest ICAO airport tests passed");
    return 0;
}
