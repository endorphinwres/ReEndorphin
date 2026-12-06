#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glu.h>
#include <stdio.h>

int main(void) {
    WNDCLASSA wc = {0};
    wc.style = CS_OWNDC; wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL); wc.lpszClassName = "VK_REG_TEST";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA("VK_REG_TEST", "RegTest", WS_OVERLAPPEDWINDOW, 0,0, 400,300, NULL,NULL, wc.hInstance, NULL);
    HDC hdc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = { sizeof(pfd), 1, 0x25, PFD_TYPE_RGBA, 32, 0,0,0,0,0,0,0,0,0,0,0,0,0, 16, 0, 0, PFD_MAIN_PLANE, 0,0,0,0 };
    SetPixelFormat(hdc, ChoosePixelFormat(hdc, &pfd), &pfd);
    HGLRC hrc = wglCreateContext(hdc);
    wglMakeCurrent(hdc, hrc);

    RECT rc; GetClientRect(hwnd, &rc);
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    glViewport(0, 0, W, H);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();

    // Test 1: Nested glNewList must NOT truncate the outer display list!
    GLuint outer = glGenLists(1);
    GLuint inner = glGenLists(1);
    glNewList(outer, GL_COMPILE_AND_EXECUTE);
      glNewList(inner, GL_COMPILE_AND_EXECUTE); // nested (invalid per GL 1.1) -> must be ignored!
        glColor4f(1, 0, 0, 1);
        glBegin(GL_QUADS);
          glVertex3f(-1, -1, 0); glVertex3f(0, -1, 0); glVertex3f(0, 1, 0); glVertex3f(-1, 1, 0);
        glEnd();
      glEndList();
      // Second quad AFTER nested glEndList -> MUST still be recorded into outer!
      glColor4f(0, 1, 0, 1);
      glBegin(GL_QUADS);
        glVertex3f(0, -1, 0); glVertex3f(1, -1, 0); glVertex3f(1, 1, 0); glVertex3f(0, 1, 0);
      glEnd();
    glEndList();

    // Replay outer on a fresh frame and verify BOTH left (red) and right (green) halves rendered!
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glCallList(outer);
    unsigned char pxL[4] = {0}, pxR[4] = {0};
    glReadPixels(W / 4, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pxL);
    glReadPixels((3 * W) / 4, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pxR);
    printf("NestedDisplayList replay: Left=(%u,%u,%u) [expect 255,0,0] Right=(%u,%u,%u) [expect 0,255,0]\n",
           pxL[0], pxL[1], pxL[2], pxR[0], pxR[1], pxR[2]);

    // Test 2: 3000 state-changing draws in 1 frame (previously overflowed 2048 UBO slots!)
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    for (int i = 0; i < 3000; ++i) {
        if (i & 1) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        glBegin(GL_TRIANGLES);
          glColor4f(0, 0, 1, 1);
          glVertex3f(-1, -1, 0); glVertex3f(1, -1, 0); glVertex3f(0, 1, 0);
        glEnd();
    }
    unsigned char pxB[4] = {0};
    glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pxB);
    printf("3000-draw UBO dedup test: Center=(%u,%u,%u) [expect 0,0,255]\n", pxB[0], pxB[1], pxB[2]);

    // Test 3: Endorphin selection marquee box (glLineStipple(2, 0xAAAA) + GL_LINE_STIPPLE +
    // glOrtho(0,W,0,H,-1,1) + glPolygonMode(GL_FRONT_AND_BACK, GL_LINE) + GL_QUADS + reversed drag + GL_CULL_FACE)
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_LIGHTING);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glLineStipple(2, 0xAAAA);
    glEnable(GL_LINE_STIPPLE);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0.0, (double)W, 0.0, (double)H, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glColor3f(1.0f, 1.0f, 1.0f);
    // Reversed drag (x0 > x1, y0 > y1 -> CW winding) to verify all drag directions render!
    int x0 = 260, y0 = 200, x1 = 60, y1 = 60;
    glBegin(GL_QUADS);
      glVertex2i(x0, y0);
      glVertex2i(x1, y0);
      glVertex2i(x1, y1);
      glVertex2i(x0, y1);
    glEnd();
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDisable(GL_LINE_STIPPLE);
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW); glPopMatrix();

    // Sample all 4 edges (3px band around integer coord for Vulkan half-pixel line rasterization)
    unsigned char edgeBuf[200 * 3 * 4] = {0};
    int topLit = 0, topGap = 0, botLit = 0, leftLit = 0, rightLit = 0;

    glReadPixels(70, y0 - 1, 180, 3, GL_RGBA, GL_UNSIGNED_BYTE, edgeBuf);
    for (int i = 0; i < 180; ++i) {
        int lit = (edgeBuf[(0 * 180 + i) * 4] > 200) || (edgeBuf[(1 * 180 + i) * 4] > 200) || (edgeBuf[(2 * 180 + i) * 4] > 200);
        if (lit) ++topLit; else ++topGap;
    }
    glReadPixels(70, y1 - 1, 180, 3, GL_RGBA, GL_UNSIGNED_BYTE, edgeBuf);
    for (int i = 0; i < 180; ++i) {
        int lit = (edgeBuf[(0 * 180 + i) * 4] > 200) || (edgeBuf[(1 * 180 + i) * 4] > 200) || (edgeBuf[(2 * 180 + i) * 4] > 200);
        if (lit) ++botLit;
    }
    glReadPixels(x1 - 1, 70, 3, 120, GL_RGBA, GL_UNSIGNED_BYTE, edgeBuf);
    for (int j = 0; j < 120; ++j) {
        int lit = (edgeBuf[(j * 3 + 0) * 4] > 200) || (edgeBuf[(j * 3 + 1) * 4] > 200) || (edgeBuf[(j * 3 + 2) * 4] > 200);
        if (lit) ++leftLit;
    }
    glReadPixels(x0 - 1, 70, 3, 120, GL_RGBA, GL_UNSIGNED_BYTE, edgeBuf);
    for (int j = 0; j < 120; ++j) {
        int lit = (edgeBuf[(j * 3 + 0) * 4] > 200) || (edgeBuf[(j * 3 + 1) * 4] > 200) || (edgeBuf[(j * 3 + 2) * 4] > 200);
        if (lit) ++rightLit;
    }
    // Center pixel must remain dark (no interior diagonal line across marquee box!)
    unsigned char pxMid[4] = {0};
    glReadPixels((x0 + x1) / 2, (y0 + y1) / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pxMid);
    printf("Marquee box stipple test: top=%d/%d bot=%d left=%d right=%d center=(%u,%u,%u) [expect ~90/~90 ~90 ~60 ~60 center=0,0,0]\n",
           topLit, topGap, botLit, leftLit, rightLit, pxMid[0], pxMid[1], pxMid[2]);

    // Test 4: Extended far clipping plane (large environment zoom-out test)
    // App requests zFar=50.0, but geometry at z=-5000.0 (100x past zFar) must still render cleanly!
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glFrustum(-0.08, 0.08, -0.06, 0.06, 0.1, 50.0);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glColor3f(0.0f, 1.0f, 0.0f);
    glBegin(GL_QUADS);
      glVertex3f(-2000.0f, -2000.0f, -5000.0f);
      glVertex3f( 2000.0f, -2000.0f, -5000.0f);
      glVertex3f( 2000.0f,  2000.0f, -5000.0f);
      glVertex3f(-2000.0f,  2000.0f, -5000.0f);
    glEnd();
    unsigned char pxFar[4] = {0};
    glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pxFar);
    printf("Far-clip extend test (z=-5000 with zFar=50): center=(%u,%u,%u) [expect 0,255,0]\n",
           pxFar[0], pxFar[1], pxFar[2]);

    wglDeleteContext(hrc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);
    return (pxL[0] == 255 && pxR[1] == 255 && pxB[2] == 255 &&
            topLit > 40 && topGap > 40 && botLit > 40 && leftLit > 30 && rightLit > 30 && pxMid[0] == 0 &&
            pxFar[0] == 0 && pxFar[1] == 255 && pxFar[2] == 0) ? 0 : 1;
}
