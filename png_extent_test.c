/* png_extent_test: dv_png_check_end walks chunk headers and says how a PNG file ends. */
#include "dv_png_extent.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(name, cond) do { gboolean ok_ = (cond); printf ("%s  %s\n", ok_ ? "PASS" : "FAIL", name); if (!ok_) fails++; } while (0)

int
main (void)
{
    char *dir = g_dir_make_tmp ("pngext-XXXXXX", NULL);
    GdkPixbuf *pb = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, 16, 16);
    gdk_pixbuf_fill (pb, 0xff8000ff);
    char *good = g_build_filename (dir, "good.png", NULL);
    gdk_pixbuf_save (pb, good, "png", NULL, NULL);
    gchar *d; gsize n;
    g_file_get_contents (good, &d, &n, NULL);

    goffset end = -1;
    CHECK ("clean png", dv_png_check_end (good, &end) == DV_PNG_CLEAN && end == (goffset) n);

    for (int pad = 1; pad <= 2; pad++) {
        char *name = g_strdup_printf ("pad%d.png", pad);
        char *p = g_build_filename (dir, name, NULL);
        guint8 *buf = g_malloc0 (n + 4096);
        memcpy (buf, d, n);
        if (pad == 2) memset (buf + n, 0xAB, 4096);
        g_file_set_contents (p, (gchar *) buf, (gssize) (n + (pad == 1 ? 4096 : 5)), NULL);
        end = -1;
        CHECK (pad == 1 ? "NUL padding after IEND is trailing data" : "garbage after IEND is trailing data",
               dv_png_check_end (p, &end) == DV_PNG_TRAILING && end == (goffset) n);
        g_free (buf); g_free (p); g_free (name);
    }

    char *cut = g_build_filename (dir, "cut.png", NULL);
    g_file_set_contents (cut, d, (gssize) (n - 20), NULL);
    CHECK ("truncated png has no end", dv_png_check_end (cut, &end) == DV_PNG_NO_END);

    char *huge = g_build_filename (dir, "huge.png", NULL);   /* a 16x16 png then 3 GB of nothing, sparse */
    g_file_set_contents (huge, d, (gssize) n, NULL);
    FILE *f = fopen (huge, "r+b");
    CHECK ("sparse 3 GB tail", f && ftruncate (fileno (f), (off_t) 3 << 30) == 0);
    if (f) fclose (f);
    gint64 t0 = g_get_monotonic_time ();
    end = -1;
    CHECK ("3 GB tail is trailing, found without reading it", dv_png_check_end (huge, &end) == DV_PNG_TRAILING && end == (goffset) n);
    CHECK ("... in well under a second", g_get_monotonic_time () - t0 < 1000000);

    const char *jpegish = "\xff\xd8\xff\xe0 not a png at all, long enough to pass the size check";
    char *notpng = g_build_filename (dir, "x.png", NULL);
    g_file_set_contents (notpng, jpegish, -1, NULL);
    CHECK ("not a png", dv_png_check_end (notpng, &end) == DV_PNG_NOT_PNG);
    CHECK ("missing file", dv_png_check_end ("/nonexistent/x.png", &end) == DV_PNG_NOT_PNG);

    char *bad = g_build_filename (dir, "badlen.png", NULL);   /* first chunk claims 2 GB */
    guint8 raw[40] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0xFF, 0xFF, 0xFF, 0xFF, 'I', 'H', 'D', 'R' };
    g_file_set_contents (bad, (gchar *) raw, sizeof raw, NULL);
    CHECK ("absurd chunk length ends the walk", dv_png_check_end (bad, &end) == DV_PNG_NO_END);

    printf ("failures: %d\n", fails);
    return fails ? 1 : 0;
}
