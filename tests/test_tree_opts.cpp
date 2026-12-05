#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "user32.lib")

struct FakeNode {
    std::string name;
    std::vector<FakeNode*> children;
};

static std::string getItemText(HWND hwnd, HTREEITEM item) {
    char buf[512] = {};
    TVITEMA tvi = {};
    tvi.mask = TVIF_TEXT;
    tvi.hItem = item;
    tvi.pszText = buf;
    tvi.cchTextMax = sizeof(buf);
    if (!SendMessageA(hwnd, TVM_GETITEMA, 0, reinterpret_cast<LPARAM>(&tvi))) return "";
    return buf;
}

static HTREEITEM insertItem(HWND hwnd, HTREEITEM parent, const char* text) {
    TVINSERTSTRUCTA tvis = {};
    tvis.hParent = parent;
    tvis.hInsertAfter = TVI_LAST;
    tvis.item.mask = TVIF_TEXT;
    tvis.item.pszText = const_cast<char*>(text);
    return reinterpret_cast<HTREEITEM>(SendMessageA(hwnd, TVM_INSERTITEMA, 0, reinterpret_cast<LPARAM>(&tvis)));
}

static void fastPrune(HWND hwnd, HTREEITEM parent, FakeNode* node) {
    if (!parent || !node) return;
    HTREEITEM item = reinterpret_cast<HTREEITEM>(SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_CHILD, reinterpret_cast<LPARAM>(parent)));
    if (!item) return;

    std::unordered_map<std::string, FakeNode*> childMap;
    childMap.reserve(node->children.size());
    for (FakeNode* c : node->children) {
        if (c) childMap.emplace(c->name, c);
    }

    while (item) {
        HTREEITEM next = reinterpret_cast<HTREEITEM>(SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_NEXT, reinterpret_cast<LPARAM>(item)));
        std::string txt = getItemText(hwnd, item);
        auto it = childMap.find(txt);
        if (it != childMap.end()) {
            fastPrune(hwnd, item, it->second);
        } else {
            SendMessageA(hwnd, TVM_DELETEITEM, 0, reinterpret_cast<LPARAM>(item));
        }
        item = next;
    }
}

static int countChildren(HWND hwnd, HTREEITEM parent) {
    int n = 0;
    HTREEITEM item = reinterpret_cast<HTREEITEM>(SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_CHILD, reinterpret_cast<LPARAM>(parent)));
    while (item) {
        n++;
        item = reinterpret_cast<HTREEITEM>(SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_NEXT, reinterpret_cast<LPARAM>(item)));
    }
    return n;
}

int main() {
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_TREEVIEW_CLASSES };
    InitCommonControlsEx(&icc);

    HWND tv = CreateWindowExA(0, WC_TREEVIEWA, "", WS_POPUP, 0, 0, 300, 500, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (!tv) { printf("FAIL: CreateWindowExA\n"); return 1; }

    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);

    const int N = 2000;
    FakeNode world{ "World", {} };
    std::vector<FakeNode> objs(N);
    std::vector<FakeNode> subObjs(N);

    SendMessageA(tv, WM_SETREDRAW, FALSE, 0);
    HTREEITEM root = insertItem(tv, TVI_ROOT, "World");

    // Test O(1) cached find-or-insert for N objects + sub-children
    QueryPerformanceCounter(&t0);
    std::unordered_map<HTREEITEM, std::unordered_map<std::string, HTREEITEM>> cache;
    auto cachedFind = [&](HTREEITEM parent, const char* name) -> HTREEITEM {
        auto pit = cache.find(parent);
        if (pit == cache.end()) {
            auto& m = cache[parent];
            HTREEITEM c = reinterpret_cast<HTREEITEM>(SendMessageA(tv, TVM_GETNEXTITEM, TVGN_CHILD, reinterpret_cast<LPARAM>(parent)));
            while (c) {
                m.emplace(getItemText(tv, c), c);
                c = reinterpret_cast<HTREEITEM>(SendMessageA(tv, TVM_GETNEXTITEM, TVGN_NEXT, reinterpret_cast<LPARAM>(c)));
            }
            pit = cache.find(parent);
        }
        auto it = pit->second.find(name);
        return (it != pit->second.end()) ? it->second : nullptr;
    };

    for (int i = 0; i < N; ++i) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Object_%04d", i);
        objs[i].name = buf;
        subObjs[i].name = "Mesh";
        objs[i].children.push_back(&subObjs[i]);
        world.children.push_back(&objs[i]);

        HTREEITEM hObj = cachedFind(root, objs[i].name.c_str());
        if (!hObj) {
            hObj = insertItem(tv, root, objs[i].name.c_str());
            cache[root].emplace(objs[i].name, hObj);
        }
        HTREEITEM hSub = cachedFind(hObj, "Mesh");
        if (!hSub) {
            hSub = insertItem(tv, hObj, "Mesh");
            cache[hObj].emplace("Mesh", hSub);
        }
    }
    // Second pass (all cache hits!)
    int hits = 0;
    for (int i = 0; i < N; ++i) {
        HTREEITEM hObj = cachedFind(root, objs[i].name.c_str());
        if (hObj && cachedFind(hObj, "Mesh")) hits++;
    }
    QueryPerformanceCounter(&t1);
    double insertAndLookupMs = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;

    // Now delete 500 objects from model and run fastPrune
    world.children.erase(world.children.begin() + 500, world.children.begin() + 1000);
    // Also remove sub-child from Object_0000
    objs[0].children.clear();

    QueryPerformanceCounter(&t0);
    fastPrune(tv, root, &world);
    QueryPerformanceCounter(&t1);
    double pruneMs = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
    SendMessageA(tv, WM_SETREDRAW, TRUE, 0);

    int remaining = countChildren(tv, root);
    HTREEITEM firstObj = reinterpret_cast<HTREEITEM>(SendMessageA(tv, TVM_GETNEXTITEM, TVGN_CHILD, reinterpret_cast<LPARAM>(root)));
    int firstObjSubs = countChildren(tv, firstObj);

    DestroyWindow(tv);

    printf("hits=%d/%d remaining=%d/1500 firstObjSubs=%d/0 insertLookupMs=%.2f pruneMs=%.2f\n",
           hits, N, remaining, firstObjSubs, insertAndLookupMs, pruneMs);
    if (hits != N || remaining != 1500 || firstObjSubs != 0) {
        printf("FAIL!\n");
        return 1;
    }
    printf("PASS!\n");
    return 0;
}
