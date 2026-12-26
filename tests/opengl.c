// A host-owned macOS core-profile context with no window or display surface.
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <assert.h>
#include <stdio.h>
#include "../src/bridge.c"

int main(void) {
    CGLPixelFormatAttribute attributes[] = {
        kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core,
        kCGLPFAAllowOfflineRenderers, 0
    };
    CGLPixelFormatObj format = NULL;
    GLint count = 0;
    CGLContextObj ctx = NULL;
    if (CGLChoosePixelFormat(attributes, &format, &count) || !count ||
        CGLCreateContext(format, NULL, &ctx) || CGLSetCurrentContext(ctx)) {
        fprintf(stderr, "No CGL context available\n");
        return 77;
    }
    CGLReleasePixelFormat(format);
    GLuint fbo, texture;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    mpv_handle *h = mpv_create();
    assert(h);
    assert(mpv_set_option_string(h, "vo", "libmpv") == 0);
    assert(mpv_set_option_string(h, "pause", "yes") == 0);
    assert(mpv_initialize(h) == 0);
    resources *r = bmpv_new(h);
    assert(r);
    int rc = bmpv_renderer(r, 1);
    if (rc < 0) {
        fprintf(stderr, "OpenGL init failed: %s\n", mpv_error_string(rc));
        mpv_terminate_destroy(h);
        return 1;
    }
    unsigned char icc[4] = {0, 0, 0, 4};
    assert(bmpv_icc(r, icc, sizeof(icc)) == 0);
    mpv_render_frame_info info = {0};
    assert(bmpv_frame_info(r, &info) == 0);
    char ppm[1024] = "P6\n16 16\n255\n";
    size_t off = strlen(ppm);
    for (int i = 0; i < 256; i++) memcpy(ppm + off + 3*i, "z!!", 3);
    assert(bmpv_register(r, "color", ppm, off + 3*256) == 0);
    const char *args[] = {"loadfile", "color://color.ppm", NULL};
    assert(mpv_command(h, args) == 0);
    unsigned char pixel[4] = {0};
    for (int i = 0; i < 150; ++i) {
        mpv_wait_event(h, 0.02);
        if (!bmpv_update(r)) continue;
        assert(bmpv_gl_frame(r, fbo, 64, 64, 0) == 0);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        bmpv_swap(r);
        if (pixel[0] > 100 && pixel[0] < 145 && pixel[1] < 55 && pixel[2] < 55) break;
    }
    fprintf(stderr, "OpenGL center RGB %d %d %d\n", pixel[0], pixel[1], pixel[2]);
    assert(pixel[0] > 100 && pixel[0] < 145 && pixel[1] < 55 && pixel[2] < 55);
    bmpv_destroy(r);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &texture);
    CGLSetCurrentContext(NULL);
    CGLReleaseContext(ctx);
}
