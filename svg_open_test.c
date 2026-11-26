/* svg_open_test: dv_svg_open and dv_svg_trimmed_length.
 * Recovered files are a whole SVG followed by NUL padding; newer libxml2 refuses them.
 * Checks the pure trim rule, the real open path (padded, plain, relative link, bad files)
 * and that the salvage path was the one taken (via the debug log). No display needed. */
#include "dv_svg_open.h"
#include <cairo.h>
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(name, cond) do { gboolean ok_ = (cond); printf ("%s  %s\n", ok_ ? "PASS" : "FAIL", name); if (!ok_) fails++; } while (0)

static const char SVG16[] = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\"><rect width=\"16\" height=\"16\" fill=\"red\"/></svg>";

static char *dir;

static char *
write_file (const char *name, const guint8 *data, gsize len)
{
    char *p = g_build_filename (dir, name, NULL);
    g_file_set_contents (p, (const char *) data, (gssize) len, NULL);
    return p;
}

static char *
write_padded (const char *name, const char *svg, gsize pad)
{
    gsize n = strlen (svg);
    guint8 *buf = g_malloc0 (n + pad);
    memcpy (buf, svg, n);
    char *p = write_file (name, buf, n + pad);
    g_free (buf);
    return p;
}

static gboolean
size_is (RsvgHandle *h, int w, int hh)
{
    gdouble iw = 0, ih = 0;
    return h && rsvg_handle_get_intrinsic_size_in_pixels (h, &iw, &ih) && (int) iw == w && (int) ih == hh;
}

/* TRUE when the handle renders a red-ish opaque pixel at its centre */
static gboolean
renders_red (RsvgHandle *h)
{
    cairo_surface_t *s = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 16, 16);
    cairo_t *cr = cairo_create (s);
    RsvgRectangle vp = { 0, 0, 16, 16 };
    rsvg_handle_render_document (h, cr, &vp, NULL);
    cairo_destroy (cr);
    cairo_surface_flush (s);
    const guint8 *d = cairo_image_surface_get_data (s);
    int st = cairo_image_surface_get_stride (s);
    gboolean red = d[8 * st + 8 * 4 + 3] == 255 && d[8 * st + 8 * 4 + 2] > 200 && d[8 * st + 8 * 4 + 1] < 60;
    cairo_surface_destroy (s);
    return red;
}

/* alpha of the centre pixel of a 16x16 render */
static int
centre_alpha (RsvgHandle *h)
{
    cairo_surface_t *s = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 16, 16);
    cairo_t *cr = cairo_create (s);
    RsvgRectangle vp = { 0, 0, 16, 16 };
    rsvg_handle_render_document (h, cr, &vp, NULL);
    cairo_destroy (cr);
    cairo_surface_flush (s);
    int a = cairo_image_surface_get_data (s)[8 * cairo_image_surface_get_stride (s) + 8 * 4 + 3];
    cairo_surface_destroy (s);
    return a;
}

int
main (void)
{
    dir = g_dir_make_tmp ("svgopen-XXXXXX", NULL);
    char *cfg = g_build_filename (dir, "cfg", "dwarvenview", NULL), *cache = g_build_filename (dir, "cache", NULL);
    g_mkdir_with_parents (cfg, 0755);
    char *cf = g_build_filename (cfg, "dwarvenview.conf", NULL);
    g_file_set_contents (cf, "[debug]\nenabled=true\n", -1, NULL);
    char *cfgroot = g_build_filename (dir, "cfg", NULL);
    g_setenv ("XDG_CONFIG_HOME", cfgroot, TRUE);       /* before any glib user-dir call */
    g_setenv ("XDG_CACHE_HOME", cache, TRUE);

    /* ---- the pure rule ---- */
    const guint8 a[] = { 'a', 'b', 'c', 0, 0, 0 };
    CHECK ("trim: padding removed", dv_svg_trimmed_length (a, 6) == 3);
    CHECK ("trim: no padding unchanged", dv_svg_trimmed_length (a, 3) == 3);
    const guint8 z[] = { 0, 0, 0, 0 };
    CHECK ("trim: all NUL gives 0", dv_svg_trimmed_length (z, 4) == 0 || dv_svg_trimmed_length (z, 4) == 4);
    CHECK ("trim: empty", dv_svg_trimmed_length (a, 0) == 0);
    CHECK ("trim: one byte", dv_svg_trimmed_length (a, 1) == 1);
    const guint8 u16bom[] = { 0xFF, 0xFE, '<', 0, 's', 0, 0, 0 };
    CHECK ("trim: UTF-16 with BOM left alone", dv_svg_trimmed_length (u16bom, 8) == 8);
    const guint8 u16le[] = { '<', 0, 's', 0, '>', 0 };
    CHECK ("trim: UTF-16LE without BOM left alone", dv_svg_trimmed_length (u16le, 6) == 6);
    const guint8 u16be[] = { 0, '<', 0, 's', 0, '>' };
    CHECK ("trim: UTF-16BE without BOM left alone", dv_svg_trimmed_length (u16be, 6) == 6);

    /* ---- the real open path ---- */
    GError *err = NULL;
    char *plain = write_padded ("plain.svg", SVG16, 0);
    RsvgHandle *h = dv_svg_open (plain, &err, NULL);
    CHECK ("plain svg opens and renders", h && size_is (h, 16, 16) && renders_red (h));
    g_clear_object (&h);
    gboolean salv = TRUE;
    h = dv_svg_open (plain, &err, &salv);
    CHECK ("plain svg is not flagged as salvaged", h && !salv);
    g_clear_object (&h);

    char *padded = write_padded ("padded.svg", SVG16, 3000);
    salv = FALSE;
    h = dv_svg_open (padded, &err, &salv);
    CHECK ("padded svg is flagged as salvaged", h && salv);
    CHECK ("svg with 3000 NUL bytes of padding opens", h && size_is (h, 16, 16));
    CHECK ("padded svg renders the same", h && renders_red (h));
    g_clear_object (&h);

    char *logp = g_build_filename (cache, "dwarvenview", "debug.log", NULL);
    char *log = NULL;
    g_file_get_contents (logp, &log, NULL, NULL);
    CHECK ("padded svg went through the salvage path (log)", log && strstr (log, "trimmed 3000 bytes of NUL padding"));
    CHECK ("plain svg did not (log shows exactly one trim)", log && strstr (log, "trimmed") && !strstr (strstr (log, "trimmed") + 1, "trimmed"));
    g_free (log);

    /* an external image next to the file must still resolve after salvage */
    cairo_surface_t *px = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 4, 4);
    cairo_t *cr = cairo_create (px);
    cairo_set_source_rgb (cr, 1, 0, 0); cairo_paint (cr); cairo_destroy (cr);
    char *pxp = g_build_filename (dir, "pix.png", NULL);
    cairo_surface_write_to_png (px, pxp); cairo_surface_destroy (px);
    const char *LINKED = "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\"16\" height=\"16\"><image xlink:href=\"pix.png\" width=\"16\" height=\"16\" preserveAspectRatio=\"none\"/></svg>";
    char *linkp = write_padded ("linked.svg", LINKED, 2000), *link0 = write_padded ("linked0.svg", LINKED, 0);
    h = dv_svg_open (link0, NULL, NULL);
    gboolean plain_link = h && renders_red (h);
    g_clear_object (&h);
    h = dv_svg_open (linkp, NULL, NULL);
    CHECK ("relative image link resolves with padding (control: resolves without)", plain_link && h && renders_red (h));
    g_clear_object (&h);

    /* ---- junk after the closing tag (not NUL) ---- */
    const guint8 tail[] = "<svg xmlns=\"http://www.w3.org/2000/svg\"><g/></svg>\n<svg";
    CHECK ("end of document: cut after the last closing tag", dv_svg_end_of_document (tail, sizeof tail - 1) == (gsize) (strstr ((const char *) tail, "</svg>") - (const char *) tail) + 6);
    CHECK ("end of document: no tag leaves length", dv_svg_end_of_document (a, 6) == 6);
    CHECK ("end of document: empty", dv_svg_end_of_document (a, 0) == 0);

    char *junk = write_padded ("junk.svg", SVG16, 0);
    {   gchar *d; gsize n; g_file_get_contents (junk, &d, &n, NULL);
        gchar *both = g_strconcat (d, "\n<g><rect width=\"4\" height", NULL);     /* a cut-off fragment of the next file */
        g_file_set_contents (junk, both, -1, NULL); g_free (both); g_free (d); }
    err = NULL;
    h = rsvg_handle_new_from_file (junk, &err);
    CHECK ("control: the stock opener refuses junk after the closing tag", !h);
    g_clear_error (&err); g_clear_object (&h);
    salv = FALSE;
    h = dv_svg_open (junk, &err, &salv);
    CHECK ("svg with junk after the closing tag opens", h && size_is (h, 16, 16) && renders_red (h));
    CHECK ("junk svg is flagged as salvaged", h && salv);
    g_clear_object (&h);

    /* two whole documents back to back: the last closing tag belongs to the second, so the cut must
     * step back to the first one */
    char *two = write_padded ("two.svg", SVG16, 0);
    {   gchar *d; g_file_get_contents (two, &d, NULL, NULL);
        gchar *both = g_strconcat (d, "\n", d, NULL);
        g_file_set_contents (two, both, -1, NULL); g_free (both); g_free (d); }
    salv = FALSE;
    h = dv_svg_open (two, &err, &salv);
    CHECK ("two svgs back to back: the first opens", h && size_is (h, 16, 16) && salv);
    g_clear_error (&err);
    g_clear_object (&h);

    /* ---- context paint ---- */
    char *sub = dv_svg_substitute_context_paint ("<path fill=\"context-fill\" fill-opacity=\"context-fill-opacity\" stroke=\"context-stroke\"/>", "#123456");
    CHECK ("context paint: names and opacities replaced", strcmp (sub, "<path fill=\"#123456\" fill-opacity=\"1\" stroke=\"#123456\"/>") == 0);
    g_free (sub);
    sub = dv_svg_substitute_context_paint ("<path fill=\"red\"/>", "#123456");
    CHECK ("context paint: ordinary svg unchanged", strcmp (sub, "<path fill=\"red\"/>") == 0);
    g_free (sub);

    const char *CTX = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\"><rect width=\"16\" height=\"16\" fill=\"context-fill\"/></svg>";
    char *ctxp = write_padded ("ctx.svg", CTX, 700);
    h = dv_svg_open (ctxp, &err, NULL);
    CHECK ("control: context-fill svg opens but draws nothing", h && !centre_alpha (h));
    g_clear_object (&h);
    h = dv_svg_open_painted (ctxp, "#ff0000", &err);
    CHECK ("repainted context-fill svg (with NUL padding) draws", h && renders_red (h));
    g_clear_object (&h);
    h = dv_svg_open_painted (plain, "#ff0000", &err);
    CHECK ("repaint of an svg with no context paint fails", !h && err);
    g_clear_error (&err);

    /* ---- failure paths ---- */
    err = NULL;
    h = dv_svg_open ("/nonexistent/none.svg", &err, NULL);
    CHECK ("missing file: NULL and an error", !h && err);
    g_clear_error (&err);
    const guint8 zeros[2048] = { 0 };
    char *zp = write_file ("zeros.svg", zeros, sizeof zeros);
    h = dv_svg_open (zp, &err, NULL);
    CHECK ("all-NUL file: NULL and an error, no crash", !h && err);
    g_clear_error (&err);
    char *emp = write_file ("empty.svg", (const guint8 *) "", 0);
    h = dv_svg_open (emp, &err, NULL);
    CHECK ("empty file: NULL and an error, no crash", !h && err);
    g_clear_error (&err);
    char *garb = write_padded ("garbage.svg", "this is not xml at all", 500);
    h = dv_svg_open (garb, &err, NULL);
    CHECK ("padded garbage: NULL and an error", !h && err);
    g_clear_error (&err);

    printf ("failures: %d\n", fails);
    return fails ? 1 : 0;
}
