/* cancel_test: a superseded load must stop reading its file.
 * A JPEG followed by 6 GB of nothing makes libav read on for many seconds (measured: 14 s, 4 GB of
 * memory). Real recovered files do this for minutes. Starting another load cancels the first; its
 * libav probe has to end promptly, not run to the end of the file. Evidence is the debug log. */
#include "engine_util.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(name, cond) do { gboolean ok_ = (cond); printf ("%s  %s\n", ok_ ? "PASS" : "FAIL", name); if (!ok_) fails++; } while (0)

static void ignore_cb (GdkTexture *t, int pw, int nw, int nh, gboolean f, gpointer ud) { (void) t; (void) pw; (void) nw; (void) nh; (void) f; (void) ud; }

static int
count_lines (const char *log, const char *needle)
{
    int n = 0;
    for (const char *p = log; (p = strstr (p, needle)); p++) n++;
    return n;
}

int
main (void)
{
    char *dir = g_dir_make_tmp ("cancel-XXXXXX", NULL);
    char *cfg = g_build_filename (dir, "cfg", NULL), *cache = g_build_filename (dir, "cache", NULL);
    char *cd = g_build_filename (cfg, "dwarvenview", NULL);
    g_mkdir_with_parents (cd, 0755);
    char *cf = g_build_filename (cd, "dwarvenview.conf", NULL);
    g_file_set_contents (cf, "[debug]\nenabled=true\n", -1, NULL);
    g_setenv ("XDG_CONFIG_HOME", cfg, TRUE);
    g_setenv ("XDG_CACHE_HOME", cache, TRUE);

    GdkPixbuf *pb = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, 16, 16);
    gdk_pixbuf_fill (pb, 0x00ff00ff);
    char *small = g_build_filename (dir, "small.jpg", NULL), *big = g_build_filename (dir, "big.jpg", NULL);
    gdk_pixbuf_save (pb, small, "jpeg", NULL, NULL);
    gdk_pixbuf_save (pb, big, "jpeg", NULL, NULL);
    FILE *f = fopen (big, "r+b");
    CHECK ("fixture: jpeg with a 6 GB tail", f && ftruncate (fileno (f), (off_t) 6 << 30) == 0);
    if (f) fclose (f);

    DvEngine *e = dv_engine_new ();
    dv_engine_load (e, big, ignore_cb, NULL, FALSE, 0.0);
    spin_ms (300);                                   /* libav is now busy inside the big file */
    DvLoad r;
    load_sync (e, small, &r);                        /* supersedes it */
    CHECK ("the new load completes", r.final && !r.failed);
    g_clear_object (&r.tex);
    spin_ms (3000);                                  /* generous: the abandoned probe should be long over */

    char *logp = g_build_filename (cache, "dwarvenview", "debug.log", NULL);
    char *log = NULL;
    g_file_get_contents (logp, &log, NULL, NULL);
    int returned = log ? count_lines (log, "avformat_find_stream_info returned") : 0;
    printf ("INFO  find_stream_info returns in the log after 3.3 s: %d (2 = the abandoned load stopped)\n", returned);
    CHECK ("the abandoned load stopped reading within 3 s", returned >= 2);
    g_free (log);

    dv_engine_free (e);
    printf ("failures: %d\n", fails);
    return fails ? 1 : 0;
}
