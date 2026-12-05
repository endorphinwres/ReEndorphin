#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glu.h>
#include <stdio.h>

int main(void) { setvbuf(stdout, NULL, _IONBF, 0); printf("start\n");
    WNDCLASSA wc = {0};
    wc.style = CS_OWNDC; wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL); wc.lpszClassName = "VK_DL_BENCH";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA("VK_DL_BENCH", "DLBench", WS_OVERLAPPEDWINDOW, 0,0, 800,600, NULL,NULL, wc.hInstance, NULL);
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

    // Create a 14,000-vertex mesh display list WITHOUT internal glColor (inherits caller glColor4f!)
    GLuint meshDL = glGenLists(1);
    glNewList(meshDL, GL_COMPILE);
    glBegin(GL_TRIANGLES);
    for (int i = 0; i < 4667; ++i) {
        glNormal3f(0, 0, 1);
        float s = (i == 0) ? 0.5f : 0.005f; glVertex3f(-s, -s, 0.0f); glVertex3f(s, -s, 0.0f); glVertex3f(0.0f, s, 0.0f);
    }
    glEnd();
    glEndList();

    // Verify caller color override works on GPU-baked display list!
    glDisable(GL_LIGHTING); glDisable(GL_DEPTH_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glColor4f(0.2f, 0.8f, 0.4f, 1.0f);
    glCallList(meshDL);
    unsigned char px[4] = {0};
    glReadPixels(W/2, H/2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    printf("VRAM DisplayList color override: (%u,%u,%u) [expect ~51,204,102]\n", px[0], px[1], px[2]);

    // Verify GL_SELECT picking works on GPU-baked display list!
    GLuint selBuf[32] = {0};
    glSelectBuffer(32, selBuf);
    glRenderMode(GL_SELECT);
    glInitNames();
    glPushName(0xCAFE);
    glCallList(meshDL);
    glPopName();
    GLint hits = glRenderMode(GL_RENDER);
    printf("VRAM DisplayList GL_SELECT hits: %d (name=0x%X)\n", hits, hits > 0 ? selBuf[3] : 0);

    // Benchmark: 200 frames x 50 limbs x 14,001 verts = 700,050 verts/frame!
    glEnable(GL_LIGHTING); glEnable(GL_LIGHT0); glEnable(GL_DEPTH_TEST);
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    for (int f = 0; f < 200; ++f) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        for (int limb = 0; limb < 50; ++limb) {
            glPushMatrix();
            glTranslatef((float)(limb % 10) * 0.1f - 0.5f, (float)(limb / 10) * 0.1f - 0.2f, 0.0f);
            glRotatef((float)(f + limb * 5), 0, 0, 1);
            glColor4f(0.6f, 0.7f, 0.9f, 1.0f);
            glCallList(meshDL);
            glPopMatrix();
        }
        SwapBuffers(hdc);
    }
    QueryPerformanceCounter(&t1);
    double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
    printf("700k verts/frame VRAM DL Benchmark: 200 frames in %.2f ms (%.1f FPS, %.2f ms/frame)\n",
           ms, 200000.0 / ms, ms / 200.0);

    glDeleteLists(meshDL, 1);
    wglDeleteContext(hrc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);
    return (px[1] > 190 && hits == 1) ? 0 : 1;
}


