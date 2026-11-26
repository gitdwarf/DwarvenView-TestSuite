/* damaged_test: a still image libav cannot decode is shown from gdk-pixbuf and flagged damaged.
 * Controls: an intact JPEG is not flagged; a file that is not an image still fails, not damaged.
 * Real engine, no display needed. */
#include "engine_util.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(name, cond) do { gboolean ok_ = (cond); printf ("%s  %s\n", ok_ ? "PASS" : "FAIL", name); if (!ok_) fails++; } while (0)

#define W 640
#define H 480

static char *
make_jpeg (const char *dir)
{
    GdkPixbuf *pb = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, W, H);
    guchar *px = gdk_pixbuf_get_pixels (pb);
    int rs = gdk_pixbuf_get_rowstride (pb);
    guint32 seed = 12345;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            seed = seed * 1664525u + 1013904223u;       /* noise keeps the file large enough to truncate */
            guchar *p = px + y * rs + x * 3;
            p[0] = (guchar) (x * 255 / W + (seed >> 28));
            p[1] = (guchar) (y * 255 / H + ((seed >> 24) & 15));
            p[2] = (guchar) (128 + ((seed >> 20) & 15));
        }
    char *path = g_build_filename (dir, "good.jpg", NULL);
    gdk_pixbuf_save (pb, path, "jpeg", NULL, "quality", "90", NULL);
    g_object_unref (pb);
    return path;
}

static char *
truncated_copy (const char *dir, const char *src, const char *name, double keep)
{
    gchar *d; gsize n;
    g_file_get_contents (src, &d, &n, NULL);
    char *path = g_build_filename (dir, name, NULL);
    g_file_set_contents (path, d, (gssize) (n * keep), NULL);
    g_free (d);
    return path;
}

int
main (void)
{
    char *dir = g_dir_make_tmp ("damaged-XXXXXX", NULL);
    char *good = make_jpeg (dir);
    char *cut60 = truncated_copy (dir, good, "cut60.jpg", 0.60);
    char *cut10 = truncated_copy (dir, good, "cut10.jpg", 0.10);
    char *cut1k = g_build_filename (dir, "cut1k.jpg", NULL);
    {   gchar *d; gsize n; g_file_get_contents (good, &d, &n, NULL); g_file_set_contents (cut1k, d, 1000, NULL); g_free (d); }
    char *junk = g_build_filename (dir, "junk.jpg", NULL);
    g_file_set_contents (junk, "this is not an image at all, just text\n", -1, NULL);

    DvEngine *e = dv_engine_new ();
    DvLoad r;

    load_sync (e, good, &r);
    CHECK ("intact jpeg: loads", r.final && !r.failed && r.tex);
    CHECK ("intact jpeg: not damaged", !dv_engine_is_damaged (e));
    CHECK ("intact jpeg: full size", r.w == W && r.h == H);
    g_clear_object (&r.tex);

    load_sync (e, cut1k, &r);
    CHECK ("header-only jpeg (libav refuses): shows a picture", r.final && !r.failed && r.tex);
    CHECK ("header-only jpeg: flagged damaged", dv_engine_is_damaged (e));
    CHECK ("header-only jpeg: original size reported", r.w == W && r.h == H);
    g_clear_object (&r.tex);

    /* libav is lenient with these ("EOI missing, emulating") and sets no corruption flag: they display
     * as before. Only checked for "still shows", the damaged flag is deliberately not asserted. */
    load_sync (e, cut60, &r);
    CHECK ("60% jpeg (libav lenient): still shows a picture", r.final && !r.failed && r.tex);
    g_clear_object (&r.tex);
    load_sync (e, cut10, &r);
    CHECK ("10% jpeg (libav lenient): still shows a picture", r.final && !r.failed && r.tex);
    g_clear_object (&r.tex);

    load_sync (e, junk, &r);
    CHECK ("not an image: fails, not damaged", r.final && r.failed && !dv_engine_is_damaged (e));
    g_clear_object (&r.tex);

    load_sync (e, good, &r);
    CHECK ("flag clears on the next good load", r.final && !r.failed && !dv_engine_is_damaged (e));
    g_clear_object (&r.tex);

    /* a PNG followed by 6 GB of nothing: libav would read it all (measured: minutes on real junk, 4 GB of
     * memory per load). Must load fast, show the real picture and be flagged. */
    {
        char *png = g_build_filename (dir, "tail.png", NULL);
        GdkPixbuf *pb = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, 16, 16);
        gdk_pixbuf_fill (pb, 0xff8000ff);
        gdk_pixbuf_save (pb, png, "png", NULL, NULL);
        g_object_unref (pb);
        FILE *f = fopen (png, "r+b");
        gboolean grew = f && ftruncate (fileno (f), (off_t) 6 << 30) == 0;
        if (f) fclose (f);
        CHECK ("fixture: png with a 6 GB tail", grew);
        gint64 t0 = g_get_monotonic_time ();
        load_sync (e, png, &r);
        double secs = (g_get_monotonic_time () - t0) / 1e6;
        CHECK ("png with a 6 GB tail: shows the real picture", r.final && !r.failed && r.tex && r.w == 16 && r.h == 16);
        CHECK ("png with a 6 GB tail: flagged damaged", dv_engine_is_damaged (e));
        printf ("INFO  png with 6 GB tail loaded in %.2f s\n", secs);
        CHECK ("png with a 6 GB tail: loads in under 5 s", secs < 5.0);
        g_clear_object (&r.tex);
        load_sync (e, good, &r);
        CHECK ("flag clears again after the png", !dv_engine_is_damaged (e));
        g_clear_object (&r.tex);
    }

    /* SVG: a whole document followed by NUL padding is shown, and flagged like the raster cases */
    {
        const char *svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\"><rect width=\"16\" height=\"16\" fill=\"red\"/></svg>";
        gsize n = strlen (svg);
        guint8 *buf = g_malloc0 (n + 2000);
        memcpy (buf, svg, n);
        char *padded = g_build_filename (dir, "padded.svg", NULL), *clean = g_build_filename (dir, "clean.svg", NULL);
        g_file_set_contents (padded, (gchar *) buf, (gssize) (n + 2000), NULL);
        g_file_set_contents (clean, svg, -1, NULL);
        g_free (buf);
        load_sync (e, padded, &r);
        CHECK ("padded svg: shown and flagged damaged", r.final && !r.failed && dv_engine_is_damaged (e));
        load_sync (e, clean, &r);
        CHECK ("clean svg: shown, not flagged", r.final && !r.failed && !dv_engine_is_damaged (e));
    }

    dv_engine_free (e);
    printf ("failures: %d\n", fails);
    return fails ? 1 : 0;
}
