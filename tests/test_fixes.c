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

    wglDeleteContext(hrc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);
    return (pxL[0] == 255 && pxR[1] == 255 && pxB[2] == 255) ? 0 : 1;
}
