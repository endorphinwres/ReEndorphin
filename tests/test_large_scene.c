#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return DefWindowProcA(h, m, w, l);
}

static int readLogVal(const char* path, const char* key, unsigned int* outVal) {
    FILE* fp = fopen(path, "r");
    if (!fp) return 0;
    char line[256];
    size_t klen = strlen(key);
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, key, klen) == 0 && line[klen] == '=') {
            *outVal = (unsigned int)strtoul(line + klen + 1, NULL, 10);
            fclose(fp);
            return 1;
        }
    }
    fclose(fp);
    return 0;
}

int main(void) {
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "EndorphinLargeSceneTest";
    RegisterClassA(&wc);

    HWND hwnd = CreateWindowA(wc.lpszClassName, "LargeSceneTest",
                              WS_OVERLAPPEDWINDOW, 100, 100, 320, 240,
                              NULL, NULL, wc.hInstance, NULL);
    ShowWindow(hwnd, SW_SHOW);
    HDC hdc = GetDC(hwnd);

    PIXELFORMATDESCRIPTOR pfd = { 0 };
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    int pf = ChoosePixelFormat(hdc, &pfd);
    SetPixelFormat(hdc, pf, &pfd);
    HGLRC rc = wglCreateContext(hdc);
    if (!rc || !wglMakeCurrent(hdc, rc)) {
        printf("FAIL: wglMakeCurrent failed\n");
        return 1;
    }

    RECT cr;
    GetClientRect(hwnd, &cr);
    int W = cr.right - cr.left;
    int H = cr.bottom - cr.top;
    glViewport(0, 0, W, H);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(-1.0, 1.0, -1.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);

    // ------------------------------------------------------------------
    // TEST 1: VRAM free-list reuse (20x create/delete of 200k-vert list with tail anchor)
    // ------------------------------------------------------------------
    GLuint anchorDl = glGenLists(1);
    for (int iter = 0; iter < 20; ++iter) {
        GLuint dl = glGenLists(1);
        glNewList(dl, GL_COMPILE);
        glBegin(GL_TRIANGLES);
        for (int i = 0; i < 200000; ++i) {
            glVertex3f(0.0f, 0.0f, 0.0f);
        }
        glEnd();
        glEndList();
        if (iter == 0) {
            // Allocate a tiny tail anchor so deleting dl leaves a real free-list hole (not just cursor trim!)
            glNewList(anchorDl, GL_COMPILE);
            glBegin(GL_TRIANGLES);
            for (int k = 0; k < 30; ++k) glVertex3f(0.0f, 0.0f, 0.0f);
            glEnd();
            glEndList();
        }
        glDeleteLists(dl, 1);
    }
    glDeleteLists(anchorDl, 1);

    // ------------------------------------------------------------------
    // TEST 2: Oversized (>600k verts) chunked VRAM bake + GL_POLYGON_BIT
    // ------------------------------------------------------------------
    GLuint bigList = glGenLists(1);
    glNewList(bigList, GL_COMPILE);
    glPushAttrib(GL_POLYGON_BIT);
    glDisable(GL_CULL_FACE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glBegin(GL_TRIANGLES);
    // 600,000 degenerate filler verts (exceeds single 524,286 chunk!)
    for (int i = 0; i < 600000; ++i) {
        glVertex3f(0.0f, 0.0f, 0.9f);
    }
    // Visible YELLOW quad in center [-0.2, 0.2] at z = 0.0
    glColor3f(1.0f, 1.0f, 0.0f);
    glVertex3f(-0.2f, -0.2f, 0.0f);
    glVertex3f( 0.2f, -0.2f, 0.0f);
    glVertex3f( 0.2f,  0.2f, 0.0f);
    glVertex3f(-0.2f, -0.2f, 0.0f);
    glVertex3f( 0.2f,  0.2f, 0.0f);
    glVertex3f(-0.2f,  0.2f, 0.0f);
    glEnd();
    glPopAttrib();
    glEndList();

    // Test GL_SELECT AABB picking on the 600k-vert baked list
    GLuint selBuf[64] = { 0 };
    glSelectBuffer(64, selBuf);
    glRenderMode(GL_SELECT);
    glInitNames();
    glPushName(777);
    glCallList(bigList);
    glPopName();
    GLint hits = glRenderMode(GL_RENDER);
    if (hits != 1 || selBuf[3] != 777) {
        printf("FAIL: AABB GL_SELECT on 600k baked list failed (hits=%d, name=%u)\n", hits, selBuf[3]);
        return 2;
    }
    printf("PASS: AABB GL_SELECT on 600k-vert baked list hit name=%u\n", selBuf[3]);

    // ------------------------------------------------------------------
    // TEST 3: Mid-frame flush (>1,200,000 dynamic verts in 1 frame) + depth preservation
    // ------------------------------------------------------------------
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // 3a) Draw RED quad on left [-0.9, -0.4] at closer z = +0.5 (in ortho zNear=-1,zFar=1, +0.5 maps to smaller NDC z!)
    glColor3f(1.0f, 0.0f, 0.0f);
    glBegin(GL_QUADS);
    glVertex3f(-0.9f, -0.4f, 0.5f);
    glVertex3f(-0.4f, -0.4f, 0.5f);
    glVertex3f(-0.4f,  0.4f, 0.5f);
    glVertex3f(-0.9f,  0.4f, 0.5f);
    glEnd();

    // 3b) Stream 1,200,000 dynamic verts across multiple batches to trigger >= 2 midFrameFlushes!
    glColor3f(0.1f, 0.1f, 0.1f);
    for (int b = 0; b < 20; ++b) {
        glBegin(GL_TRIANGLES);
        for (int v = 0; v < 60000; ++v) {
            glVertex3f(0.0f, 0.99f, -0.9f);
        }
        glEnd();
    }

    // 3c) Draw BLUE quad on left [-0.9, -0.4] BEHIND red quad (z = -0.5 -> farther in ortho)
    //     If depth buffer was lost on midFrameFlush, BLUE would overwrite RED!
    glColor3f(0.0f, 0.0f, 1.0f);
    glBegin(GL_QUADS);
    glVertex3f(-0.9f, -0.4f, -0.5f);
    glVertex3f(-0.4f, -0.4f, -0.5f);
    glVertex3f(-0.4f,  0.4f, -0.5f);
    glVertex3f(-0.9f,  0.4f, -0.5f);
    glEnd();

    // 3d) Draw GREEN quad on right [0.4, 0.9] AFTER midFrameFlushes (must NOT be dropped!)
    glColor3f(0.0f, 1.0f, 0.0f);
    glBegin(GL_QUADS);
    glVertex3f(0.4f, -0.4f, 0.0f);
    glVertex3f(0.9f, -0.4f, 0.0f);
    glVertex3f(0.9f,  0.4f, 0.0f);
    glVertex3f(0.4f,  0.4f, 0.0f);
    glEnd();

    // 3e) Draw the 600k-vert chunked VRAM display list (YELLOW center quad)
    glCallList(bigList);

    // Read pixels (presents frame 1 and flushes diag log!)
    unsigned char pxL[4] = {0}, pxC[4] = {0}, pxR[4] = {0};
    glReadPixels((int)(W * 0.175f), H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pxL);
    glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pxC);
    glReadPixels((int)(W * 0.825f), H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pxR);

    printf("Pixels: Left(RED)=(%u,%u,%u) Center(YELLOW)=(%u,%u,%u) Right(GREEN)=(%u,%u,%u)\n",
           pxL[0], pxL[1], pxL[2], pxC[0], pxC[1], pxC[2], pxR[0], pxR[1], pxR[2]);

    int ok = 1;
    if (pxL[0] < 200 || pxL[1] > 30 || pxL[2] > 30) {
        printf("FAIL: Left pixel should be RED (color/depth lost across midFrameFlush!)\n");
        ok = 0;
    }
    if (pxC[0] < 200 || pxC[1] < 200 || pxC[2] > 30) {
        printf("FAIL: Center pixel should be YELLOW (chunked 600k baked list failed!)\n");
        ok = 0;
    }
    if (pxR[0] > 30 || pxR[1] < 200 || pxR[2] > 30) {
        printf("FAIL: Right pixel should be GREEN (verts dropped after midFrameFlush!)\n");
        ok = 0;
    }

    // Check diagnostic log values
    unsigned int dropped = 999, flushes = 0, slabs = 99, reuses = 0, bakeRej = 99, staticVerts = 0, dynVerts = 0;
    readLogVal("endorphin_vk_diag.log", "totalDroppedVerts", &dropped);
    readLogVal("endorphin_vk_diag.log", "midFrameFlushes", &flushes);
    readLogVal("endorphin_vk_diag.log", "vramSlabs", &slabs);
    readLogVal("endorphin_vk_diag.log", "vramReuses", &reuses);
    readLogVal("endorphin_vk_diag.log", "bakeRejected", &bakeRej);
    readLogVal("endorphin_vk_diag.log", "lastFrameStaticVerts", &staticVerts);
    readLogVal("endorphin_vk_diag.log", "lastFrameDynamicVerts", &dynVerts);

    printf("Diag: dropped=%u flushes=%u slabs=%u reuses=%u bakeRejected=%u staticVerts=%u dynVerts=%u\n",
           dropped, flushes, slabs, reuses, bakeRej, staticVerts, dynVerts);

    if (dropped != 0) { printf("FAIL: totalDroppedVerts=%u (expected 0)\n", dropped); ok = 0; }
    if (flushes < 2) { printf("FAIL: midFrameFlushes=%u (expected >= 2)\n", flushes); ok = 0; }
    if (slabs != 1) { printf("FAIL: vramSlabs=%u (expected 1, VRAM free-list leaked!)\n", slabs); ok = 0; }
    if (reuses < 19) { printf("FAIL: vramReuses=%u (expected >= 19)\n", reuses); ok = 0; }
    if (bakeRej != 0) { printf("FAIL: bakeRejected=%u (expected 0)\n", bakeRej); ok = 0; }
    if (staticVerts < 600000) { printf("FAIL: staticVerts=%u (expected >= 600000)\n", staticVerts); ok = 0; }

    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(rc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);

    if (!ok) return 3;
    printf("ALL LARGE-SCENE TESTS PASSED!\n");
    return 0;
}
