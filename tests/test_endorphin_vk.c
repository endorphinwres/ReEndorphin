#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glu.h>
#include <stdio.h>
#include <string.h>

typedef void (APIENTRY *PFN_GLBLENDCOLOR)(GLclampf, GLclampf, GLclampf, GLclampf);

int main(void) {
    WNDCLASSA wc = {0};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "VK_ENDORPHIN_TEST";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA("VK_ENDORPHIN_TEST", "EndorphinVkTest", WS_OVERLAPPEDWINDOW,
                              0, 0, 640, 480, NULL, NULL, wc.hInstance, NULL);
    HDC hdc = GetDC(hwnd);

    // Exact Endorphin PFD (cDepthBits = 16!)
    PIXELFORMATDESCRIPTOR pfd = { sizeof(pfd), 1, 0x25, PFD_TYPE_RGBA, 32,
                                  0,0,0,0,0,0,0,0,0,0,0,0,0, 16, 0, 0, PFD_MAIN_PLANE, 0,0,0,0 };
    int pf = ChoosePixelFormat(hdc, &pfd);
    BOOL setOk = SetPixelFormat(hdc, pf, &pfd);
    HGLRC hrc = wglCreateContext(hdc);
    BOOL curOk = wglMakeCurrent(hdc, hrc);
    printf("Init: pf=%d setOk=%d hrc=%p curOk=%d\n", pf, setOk, (void*)hrc, curOk);
    if (!curOk) return 1;

    printf("GL_VENDOR    : %s\n", (const char*)glGetString(GL_VENDOR));
    printf("GL_RENDERER  : %s\n", (const char*)glGetString(GL_RENDERER));
    printf("GL_VERSION   : %s\n", (const char*)glGetString(GL_VERSION));
    const char* ext = (const char*)glGetString(GL_EXTENSIONS);
    printf("GL_EXTENSIONS: %s (has GL_ARB_imaging=%s)\n", ext, strstr(ext, "GL_ARB_imaging") ? "YES" : "NO");

    PFN_GLBLENDCOLOR pBlendColor = (PFN_GLBLENDCOLOR)wglGetProcAddress("glBlendColor");
    printf("glBlendColor : %p\n", (void*)pBlendColor);
    if (!pBlendColor) return 2;

    RECT rc; GetClientRect(hwnd, &rc);
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    glViewport(0, 0, W, H);
    glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
    glClearDepth(1.0);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);

    // Test 1: Distance-scaled depth precision (z=-900 vs z=-901 with near=0.1, far=2000!)
    // + Translucent Fluid Box blending over opaque red object!
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(45.0, (double)W / (double)H, 0.1, 2000.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    // Far green plane at z=-901, nearer red plane at z=-900 (16-bit depth fails here; 32-bit float depth nails it!)
    glDisable(GL_LIGHTING);
    glBegin(GL_QUADS);
    glColor4f(0.0f, 1.0f, 0.0f, 1.0f);
    glVertex3f(-500,-500,-901); glVertex3f(500,-500,-901); glVertex3f(500,500,-901); glVertex3f(-500,500,-901);
    glColor4f(1.0f, 0.0f, 0.0f, 1.0f);
    glVertex3f(-500,-500,-900); glVertex3f(500,-500,-900); glVertex3f(500,500,-900); glVertex3f(-500,500,-900);
    glEnd();

    // Translucent cyan/blue fluid box at z=-10 (Endorphin's exact fluid state!)
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.01f);
    glDepthMask(GL_FALSE);
    glBegin(GL_QUADS);
    glColor4f(0.0f, 0.5f, 1.0f, 0.5f);
    glVertex3f(-20,-20,-10); glVertex3f(20,-20,-10); glVertex3f(20,20,-10); glVertex3f(-20,20,-10);
    glEnd();
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);

    // Read center pixel: Red (255,0,0) blended 50% with (0,128,255) -> expect ~(127, 64, 127)
    unsigned char px[4] = {0};
    glReadPixels(W/2, H/2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    printf("Depth+Fluid pixel RGBA: (%u, %u, %u, %u) [expect ~127, 64, 127]\n", px[0], px[1], px[2], px[3]);

    // Test 2: Lighting + GLU quadrics + Display List + Selection Outline + Font Bitmaps
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    float lpos[4] = {1,1,2,0}, ldiff[4] = {1,1,1,1};
    glLightfv(GL_LIGHT0, GL_POSITION, lpos);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, ldiff);
    glColorMaterial(GL_FRONT_AND_BACK, GL_DIFFUSE);
    glEnable(GL_COLOR_MATERIAL);

    GLUquadric* q = gluNewQuadric();
    GLuint dl = glGenLists(1);
    glNewList(dl, GL_COMPILE_AND_EXECUTE);
    glPushMatrix();
    glTranslatef(0, 0, -5);
    glColor4f(0.7f, 0.7f, 0.9f, 1.0f);
    gluSphere(q, 1.0, 16, 12);
    glPopMatrix();
    glEndList();

    // Backface wireframe selection outline
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);
    glPolygonMode(GL_BACK, GL_LINE);
    glLineWidth(4.0f);
    glEnable(GL_POLYGON_OFFSET_LINE);
    glPolygonOffset(0.7f, 1.0f);
    glCallList(dl);
    glDisable(GL_POLYGON_OFFSET_LINE);
    glDisable(GL_CULL_FACE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    // Font bitmaps (test twice-per-frame cache!)
    GLuint fb = glGenLists(96);
    BOOL fOk1 = wglUseFontBitmapsA(hdc, 32, 96, fb);
    glDisable(GL_LIGHTING);
    glColor3f(1,1,1);
    glRasterPos2d(0.0, 0.0);
    glListBase(fb - 32);
    glCallLists(11, GL_UNSIGNED_BYTE, "Perspective");
    glDeleteLists(fb, 96);
    GLuint fb2 = glGenLists(96);
    BOOL fOk2 = wglUseFontBitmapsA(hdc, 32, 96, fb2);
    glDeleteLists(fb2, 96);
    printf("FontBitmaps: ok1=%d ok2=%d\n", fOk1, fOk2);
    SwapBuffers(hdc);

    // Test 3: CPU GL_SELECT picking on large quad whose vertices are outside the 4x4 pick box!
    GLuint selBuf[64] = {0};
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glSelectBuffer(64, selBuf);
    glRenderMode(GL_SELECT);
    glInitNames();
    glPushName(0);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPickMatrix((double)(W/2), (double)(H/2), 4.0, 4.0, vp);
    gluPerspective(45.0, (double)W / (double)H, 0.1, 2000.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glPushName(0x12345678);
    glBegin(GL_QUADS);
    glVertex3f(-50,-50,-10); glVertex3f(50,-50,-10); glVertex3f(50,50,-10); glVertex3f(-50,50,-10);
    glEnd();
    glPopName();
    GLint hits = glRenderMode(GL_RENDER);
    printf("GL_SELECT hits: %d (depth=%u, name0=0x%X, name1=0x%X)\n", hits, selBuf[0], selBuf[3], selBuf[4]);

    // Test 4: High-throughput benchmark (300 frames x 5,000 immediate-mode lit tris + glFinish + wglMakeCurrent(NULL,NULL))
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); gluPerspective(45.0, (double)W/(double)H, 0.1, 2000.0);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glEnable(GL_LIGHTING);
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    for (int f = 0; f < 300; ++f) {
        wglMakeCurrent(hdc, hrc);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        for (int obj = 0; obj < 50; ++obj) {
            glPushMatrix();
            glTranslatef((float)(obj % 10) - 5.0f, (float)(obj / 10) - 2.5f, -15.0f);
            glRotatef((float)(f + obj * 7), 0, 1, 0);
            glBegin(GL_TRIANGLES);
            for (int t = 0; t < 100; ++t) {
                glNormal3f(0, 0, 1);
                glColor4f(0.5f, 0.6f, 0.8f, 1.0f);
                glVertex3f(-0.2f, -0.2f, 0);
                glVertex3f( 0.2f, -0.2f, 0);
                glVertex3f( 0.0f,  0.2f, 0);
            }
            glEnd();
            glPopMatrix();
        }
        glFinish();
        SwapBuffers(hdc);
        wglMakeCurrent(NULL, NULL);
    }
    QueryPerformanceCounter(&t1);
    double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
    printf("Benchmark: 300 frames x 5,000 lit tris (50 objects/frame) = %.2f ms (%.1f FPS)\n", ms, 300000.0 / ms);

    gluDeleteQuadric(q);
    glDeleteLists(dl, 1);
    wglDeleteContext(hrc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);
    return 0;
}
