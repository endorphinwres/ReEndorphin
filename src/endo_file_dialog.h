#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace EndorphinFileDialog {

enum class Result {
    Cancelled = 0,
    Confirmed = 1,
    FallbackWindows = 2
};

struct FilterSpec {
    std::string label;
    std::vector<std::string> patterns; // lowercase extensions like ".fbx", or "*" for all
};

enum class SortCol : int {
    Name = 0,
    Size = 1,
    Date = 2
};

struct FileEntry {
    std::string name;
    bool        isDir = false;
    uint64_t    size  = 0;
    uint64_t    modTimeRaw = 0;
    SYSTEMTIME  modTime = {};
};

struct QuickPlace {
    std::string label;
    std::string path;
    bool        isDrive = false;
};

static std::string toLowerStr(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return out;
}

static bool dirExists(const std::string& p) {
    if (p.empty()) return false;
    DWORD attr = GetFileAttributesA(p.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

static bool fileExists(const std::string& p) {
    if (p.empty()) return false;
    DWORD attr = GetFileAttributesA(p.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

static std::string normalizeDir(std::string p) {
    for (char& c : p) if (c == '/') c = '\\';
    while (p.size() > 3 && p.back() == '\\') p.pop_back();
    if (p.size() == 2 && p[1] == ':') p.push_back('\\');
    return p;
}

static std::string parentDir(const std::string& dir) {
    std::string d = normalizeDir(dir);
    if (d.size() <= 3) return d;
    size_t sl = d.find_last_of('\\');
    if (sl == std::string::npos) return d;
    if (sl <= 2) return d.substr(0, 3);
    return d.substr(0, sl);
}

static std::string joinPath(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    if (dir.back() == '\\' || dir.back() == '/') return dir + name;
    return dir + "\\" + name;
}

static std::vector<FilterSpec> parseFilters(LPCSTR lpstrFilter) {
    std::vector<FilterSpec> out;
    if (lpstrFilter) {
        const char* p = lpstrFilter;
        while (*p) {
            std::string lbl(p);
            p += lbl.size() + 1;
            if (!*p) break;
            std::string pat(p);
            p += pat.size() + 1;

            FilterSpec fs;
            fs.label = lbl;
            size_t start = 0;
            while (start < pat.size()) {
                size_t semi = pat.find(';', start);
                std::string tok = (semi == std::string::npos) ? pat.substr(start) : pat.substr(start, semi - start);
                // trim spaces
                size_t a = tok.find_first_not_of(" \t");
                size_t b = tok.find_last_not_of(" \t");
                if (a != std::string::npos) {
                    tok = toLowerStr(tok.substr(a, b - a + 1));
                    if (tok == "*.*" || tok == "*") {
                        fs.patterns.push_back("*");
                    } else {
                        size_t dot = tok.find_last_of('.');
                        if (dot != std::string::npos) {
                            fs.patterns.push_back(tok.substr(dot)); // ".fbx"
                        }
                    }
                }
                if (semi == std::string::npos) break;
                start = semi + 1;
            }
            if (fs.patterns.empty()) fs.patterns.push_back("*");
            out.push_back(std::move(fs));
        }
    }
    if (out.empty()) {
        FilterSpec all;
        all.label = "All Files (*.*)";
        all.patterns.push_back("*");
        out.push_back(std::move(all));
    }
    return out;
}

static bool matchesFilter(const std::string& fileName, const FilterSpec& fs) {
    for (const auto& pat : fs.patterns) {
        if (pat == "*") return true;
    }
    std::string lo = toLowerStr(fileName);
    size_t dot = lo.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = lo.substr(dot);
    for (const auto& pat : fs.patterns) {
        if (ext == pat) return true;
    }
    return false;
}

static std::string formatSize(uint64_t bytes) {
    char buf[32];
    if (bytes < 1024ULL) {
        snprintf(buf, sizeof(buf), "%u B", static_cast<unsigned>(bytes));
    } else if (bytes < 1024ULL * 1024ULL) {
        snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    return buf;
}

// ============================================================================
// Modal Endorphin-Themed (#626675) File Picker State & Window
// ============================================================================
struct DialogState {
    LPOPENFILENAMEA         ofn        = nullptr;
    bool                    isSave     = false;
    std::string             title;
    std::string             curDir;
    std::vector<std::string> history;
    std::vector<FilterSpec> filters;
    int                     filterIdx  = 0;
    std::vector<QuickPlace> places;
    std::vector<FileEntry>  entries;
    std::string             searchText;
    SortCol                 sortCol    = SortCol::Name;
    bool                    sortAsc    = true;
    std::string             resultPath;
    Result                  result     = Result::Cancelled;
    bool                    done       = false;

    HWND   hwnd       = nullptr;
    HFONT  fontUi     = nullptr;
    HFONT  fontBold   = nullptr;
    HBRUSH brBg       = nullptr;
    HBRUSH brListBg   = nullptr;
    HBRUSH brEditBg   = nullptr;
    HBRUSH brBtnFace  = nullptr;
    HBRUSH brBtnHot   = nullptr;
    HBRUSH brAccent   = nullptr;
    HBRUSH brAccentHi = nullptr;
};

// Exact Camera Keyframes / Property Editor palette (#626675 slate + #4D4F56 charcoal + #476A96 blue)
static constexpr COLORREF kColBg        = RGB(98, 102, 117);  // #626675
static constexpr COLORREF kColTitleL    = RGB(48, 50, 56);    // #303238
static constexpr COLORREF kColTitleR    = RGB(98, 102, 117);  // #626675
static constexpr COLORREF kColBorder    = RGB(105, 105, 105); // #696969
static constexpr COLORREF kColBevelHi   = RGB(160, 160, 160); // #A0A0A0
static constexpr COLORREF kColBevelLo   = RGB(68, 72, 84);    // #444854
static constexpr COLORREF kColListBg    = RGB(77, 79, 86);    // #4D4F56
static constexpr COLORREF kColListAlt   = RGB(86, 90, 104);   // #565A68
static constexpr COLORREF kColListSel   = RGB(71, 106, 150);  // #476A96
static constexpr COLORREF kColEditBg    = RGB(77, 79, 86);    // #4D4F56
static constexpr COLORREF kColBtnFace   = RGB(86, 90, 104);   // #565A68
static constexpr COLORREF kColBtnHot    = RGB(68, 72, 84);    // #444854
static constexpr COLORREF kColAccent    = RGB(71, 106, 150);  // #476A96
static constexpr COLORREF kColAccentHi  = RGB(86, 124, 172);
static constexpr COLORREF kColText      = RGB(242, 244, 248);
static constexpr COLORREF kColTextMuted = RGB(206, 210, 218);
static constexpr COLORREF kColFolder    = RGB(244, 208, 128);

static constexpr int kTitleH     = 24;
static constexpr int kSidebarW   = 136;
static constexpr int kIdBtnBack  = 601;
static constexpr int kIdBtnUp    = 602;
static constexpr int kIdEditPath = 603;
static constexpr int kIdEditFind = 604;
static constexpr int kIdPlaces   = 605;
static constexpr int kIdFiles    = 606;
static constexpr int kIdEditName = 607;
static constexpr int kIdCmbType  = 608;
static constexpr int kIdBtnWin   = 609;
static constexpr int kIdBtnOk    = 610;
static constexpr int kIdBtnCanc  = 611;
static constexpr int kIdLblPath  = 612;
static constexpr int kIdLblFind  = 613;
static constexpr int kIdLblName  = 614;
static constexpr int kIdLblType  = 615;
static constexpr int kIdSortName = 616;
static constexpr int kIdSortSize = 617;
static constexpr int kIdSortDate = 618;

static SortCol g_savedSortCol = SortCol::Name;
static bool    g_savedSortAsc = true;
static bool    g_sortPrefLoaded = false;

static std::string getSortIniPath() {
    char exe[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, exe, MAX_PATH) == 0) return "";
    std::string p(exe);
    size_t sl = p.find_last_of("\\/");
    if (sl == std::string::npos) return "";
    return p.substr(0, sl + 1) + "reendo_folders.ini";
}

static void loadSortPref() {
    if (g_sortPrefLoaded) return;
    g_sortPrefLoaded = true;
    std::string ini = getSortIniPath();
    if (ini.empty()) return;
    int col = GetPrivateProfileIntA("FileDialog", "SortCol", 0, ini.c_str());
    int asc = GetPrivateProfileIntA("FileDialog", "SortAsc", 1, ini.c_str());
    if (col < 0 || col > 2) col = 0;
    g_savedSortCol = static_cast<SortCol>(col);
    g_savedSortAsc = (asc != 0);
}

static void saveSortPref(SortCol col, bool asc) {
    g_savedSortCol = col;
    g_savedSortAsc = asc;
    std::string ini = getSortIniPath();
    if (ini.empty()) return;
    char cb[8], ab[8];
    snprintf(cb, sizeof(cb), "%d", static_cast<int>(col));
    snprintf(ab, sizeof(ab), "%d", asc ? 1 : 0);
    WritePrivateProfileStringA("FileDialog", "SortCol", cb, ini.c_str());
    WritePrivateProfileStringA("FileDialog", "SortAsc", ab, ini.c_str());
}

static void updateSortHeaders(DialogState* st) {
    if (!st || !st->hwnd) return;
    const char* arrow = st->sortAsc ? " ^" : " v";
    std::string sName = "Name";
    std::string sSize = "Size";
    std::string sDate = "Date modified";
    if (st->sortCol == SortCol::Name) sName += arrow;
    if (st->sortCol == SortCol::Size) sSize += arrow;
    if (st->sortCol == SortCol::Date) sDate += arrow;
    SetDlgItemTextA(st->hwnd, kIdSortName, sName.c_str());
    SetDlgItemTextA(st->hwnd, kIdSortSize, sSize.c_str());
    SetDlgItemTextA(st->hwnd, kIdSortDate, sDate.c_str());
    InvalidateRect(GetDlgItem(st->hwnd, kIdSortName), nullptr, TRUE);
    InvalidateRect(GetDlgItem(st->hwnd, kIdSortSize), nullptr, TRUE);
    InvalidateRect(GetDlgItem(st->hwnd, kIdSortDate), nullptr, TRUE);
}

static void populateFileList(DialogState* st) {
    if (!st || !st->hwnd) return;
    st->entries.clear();

    std::string mask = joinPath(st->curDir, "*");
    WIN32_FIND_DATAA fd = {};
    HANDLE hFind = FindFirstFileA(mask.c_str(), &fd);
    std::string needle = toLowerStr(st->searchText);
    const FilterSpec& fs = st->filters[(st->filterIdx >= 0 && st->filterIdx < static_cast<int>(st->filters.size())) ? st->filterIdx : 0];

    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) continue;
            bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            std::string nm(fd.cFileName);
            if (!isDir && !matchesFilter(nm, fs)) continue;
            if (!needle.empty() && toLowerStr(nm).find(needle) == std::string::npos) continue;

            FileEntry fe;
            fe.name  = std::move(nm);
            fe.isDir = isDir;
            fe.size  = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | static_cast<uint64_t>(fd.nFileSizeLow);
            fe.modTimeRaw = (static_cast<uint64_t>(fd.ftLastWriteTime.dwHighDateTime) << 32) |
                            static_cast<uint64_t>(fd.ftLastWriteTime.dwLowDateTime);
            FILETIME lft = {};
            FileTimeToLocalFileTime(&fd.ftLastWriteTime, &lft);
            FileTimeToSystemTime(&lft, &fe.modTime);
            st->entries.push_back(std::move(fe));
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }

    const SortCol sortCol = st->sortCol;
    const bool    sortAsc = st->sortAsc;
    std::sort(st->entries.begin(), st->entries.end(), [sortCol, sortAsc](const FileEntry& a, const FileEntry& b) {
        if (sortCol == SortCol::Name) {
            if (a.isDir != b.isDir) return a.isDir > b.isDir;
            int cmp = _stricmp(a.name.c_str(), b.name.c_str());
            return sortAsc ? (cmp < 0) : (cmp > 0);
        }
        // When sorting by Date or Size, put files first so the most recent / largest scenes
        // appear immediately at the top instead of buried underneath subfolders.
        if (a.isDir != b.isDir) return a.isDir < b.isDir;
        if (sortCol == SortCol::Date) {
            if (a.modTimeRaw != b.modTimeRaw) {
                return sortAsc ? (a.modTimeRaw < b.modTimeRaw) : (a.modTimeRaw > b.modTimeRaw);
            }
        } else if (sortCol == SortCol::Size) {
            if (a.size != b.size) {
                return sortAsc ? (a.size < b.size) : (a.size > b.size);
            }
        }
        return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });

    HWND hList = GetDlgItem(st->hwnd, kIdFiles);
    if (hList) {
        SendMessageA(hList, WM_SETREDRAW, FALSE, 0);
        SendMessageA(hList, LB_RESETCONTENT, 0, 0);
        for (const auto& e : st->entries) {
            SendMessageA(hList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(e.name.c_str()));
        }
        SendMessageA(hList, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(hList, nullptr, TRUE);
    }
    SetDlgItemTextA(st->hwnd, kIdEditPath, st->curDir.c_str());
}

static void navigateTo(DialogState* st, const std::string& newDir, bool pushHistory = true) {
    std::string norm = normalizeDir(newDir);
    if (!dirExists(norm)) return;
    if (pushHistory && !st->curDir.empty() && _stricmp(st->curDir.c_str(), norm.c_str()) != 0) {
        st->history.push_back(st->curDir);
        if (st->history.size() > 32) st->history.erase(st->history.begin());
    }
    st->curDir = norm;
    populateFileList(st);
}

static void confirmSelection(DialogState* st) {
    if (!st || !st->hwnd) return;
    char buf[MAX_PATH * 2] = {};
    GetDlgItemTextA(st->hwnd, kIdEditName, buf, static_cast<int>(sizeof(buf)));
    std::string typed(buf);
    size_t a = typed.find_first_not_of(" \t\"");
    size_t b = typed.find_last_not_of(" \t\"");
    if (a == std::string::npos) {
        // Check if a folder is highlighted in the list -> open it
        HWND hList = GetDlgItem(st->hwnd, kIdFiles);
        int sel = hList ? static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0)) : -1;
        if (sel >= 0 && sel < static_cast<int>(st->entries.size())) {
            if (st->entries[sel].isDir) {
                navigateTo(st, joinPath(st->curDir, st->entries[sel].name));
                return;
            }
            typed = st->entries[sel].name;
        } else {
            return;
        }
    } else {
        typed = typed.substr(a, b - a + 1);
    }

    // Build full candidate path
    std::string fullPath;
    if ((typed.size() >= 2 && typed[1] == ':') || (typed.size() >= 2 && typed[0] == '\\' && typed[1] == '\\')) {
        fullPath = typed;
    } else {
        fullPath = joinPath(st->curDir, typed);
    }

    // If user typed or selected a directory, navigate into it instead of closing
    if (dirExists(fullPath)) {
        navigateTo(st, fullPath);
        SetDlgItemTextA(st->hwnd, kIdEditName, "");
        return;
    }

    if (st->isSave) {
        // Append default extension if none given
        size_t sl = fullPath.find_last_of("\\/");
        size_t dt = fullPath.find_last_of('.');
        if (dt == std::string::npos || (sl != std::string::npos && dt < sl)) {
            if (st->ofn && st->ofn->lpstrDefExt && st->ofn->lpstrDefExt[0]) {
                fullPath += ".";
                fullPath += st->ofn->lpstrDefExt;
            } else if (st->filterIdx >= 0 && st->filterIdx < static_cast<int>(st->filters.size()) &&
                       !st->filters[st->filterIdx].patterns.empty() &&
                       st->filters[st->filterIdx].patterns[0] != "*") {
                fullPath += st->filters[st->filterIdx].patterns[0];
            }
        }
        if (st->ofn && (st->ofn->Flags & OFN_OVERWRITEPROMPT) && fileExists(fullPath)) {
            std::string msg = fullPath + "\nalready exists. Do you want to replace it?";
            if (MessageBoxA(st->hwnd, msg.c_str(), st->title.c_str(), MB_YESNO | MB_ICONWARNING) != IDYES) {
                return;
            }
        }
    } else {
        if (st->ofn && (st->ofn->Flags & OFN_FILEMUSTEXIST) && !fileExists(fullPath)) {
            MessageBoxA(st->hwnd, "File not found. Please check the file name and try again.",
                        st->title.c_str(), MB_OK | MB_ICONWARNING);
            return;
        }
    }

    st->resultPath = fullPath;
    st->result     = Result::Confirmed;
    st->done       = true;
}

static void layoutControls(DialogState* st) {
    if (!st || !st->hwnd) return;
    RECT rc; GetClientRect(st->hwnd, &rc);
    int W = rc.right;
    int H = rc.bottom;
    if (W < 420) W = 420;
    if (H < 300) H = 300;

    int topY = kTitleH + 8;
    int findW = 154;
    int pathX = 10 + 28 + 4 + 28 + 8 + 34;
    int pathW = std::max(120, W - pathX - findW - 56);

    MoveWindow(GetDlgItem(st->hwnd, kIdBtnBack),  10, topY, 28, 22, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdBtnUp),    42, topY, 28, 22, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdLblPath),  76, topY, 34, 22, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdEditPath), pathX, topY, pathW, 22, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdLblFind),  pathX + pathW + 8, topY, 40, 22, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdEditFind), W - 10 - findW, topY, findW, 22, TRUE);

    int hdrY  = topY + 28;
    int hdrH  = 20;
    int listY = hdrY + hdrH;
    int botH  = 92;
    int listW = W - 20;
    int listH = std::max(100, H - listY - botH);

    int sbW   = GetSystemMetrics(SM_CXVSCROLL);
    int dateW = 108 + sbW + 8;
    int sizeW = 68 + 4;
    int nameW = std::max(80, listW - dateW - sizeW);

    MoveWindow(GetDlgItem(st->hwnd, kIdSortName), 10,                 hdrY, nameW, hdrH, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdSortSize), 10 + nameW,         hdrY, sizeW, hdrH, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdSortDate), 10 + nameW + sizeW, hdrY, dateW, hdrH, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdFiles),    10, listY, listW, listH, TRUE);

    int row1Y = listY + listH + 8;
    int row2Y = row1Y + 26;
    int row3Y = row2Y + 28;
    int lblW  = 78;
    int editX = 10 + lblW;
    int editW = W - editX - 10;

    MoveWindow(GetDlgItem(st->hwnd, kIdLblName),  10, row1Y, lblW, 22, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdEditName), editX, row1Y, editW, 22, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdLblType),  10, row2Y, lblW, 22, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdCmbType),  editX, row2Y, editW, 180, TRUE);

    MoveWindow(GetDlgItem(st->hwnd, kIdBtnWin),   10, row3Y, 108, 24, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdBtnOk),    W - 10 - 82 - 8 - 82, row3Y, 82, 24, TRUE);
    MoveWindow(GetDlgItem(st->hwnd, kIdBtnCanc),  W - 10 - 82, row3Y, 82, 24, TRUE);
}

static void drawOwnerButton(DialogState* st, const DRAWITEMSTRUCT* dis) {
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    bool pressed  = (dis->itemState & ODS_SELECTED) != 0;
    bool isHdr    = (dis->CtlID == kIdSortName || dis->CtlID == kIdSortSize || dis->CtlID == kIdSortDate);
    bool isHdrAct = (dis->CtlID == kIdSortName && st->sortCol == SortCol::Name) ||
                    (dis->CtlID == kIdSortSize && st->sortCol == SortCol::Size) ||
                    (dis->CtlID == kIdSortDate && st->sortCol == SortCol::Date);
    bool isAccent = (dis->CtlID == kIdBtnOk) || isHdrAct;
    HBRUSH br = isAccent ? (pressed ? st->brAccentHi : st->brAccent)
                         : (isHdr ? (pressed ? st->brListBg : st->brBtnHot)
                                  : (pressed ? st->brBtnHot : st->brBtnFace));
    FillRect(hdc, &rc, br);

    HPEN hi = CreatePen(PS_SOLID, 1, pressed ? kColBevelLo : kColBevelHi);
    HPEN lo = CreatePen(PS_SOLID, 1, pressed ? kColBevelHi : kColBevelLo);
    HGDIOBJ op = SelectObject(hdc, hi);
    MoveToEx(hdc, rc.left, rc.bottom - 1, nullptr);
    LineTo(hdc, rc.left, rc.top);
    LineTo(hdc, rc.right - 1, rc.top);
    SelectObject(hdc, lo);
    MoveToEx(hdc, rc.right - 1, rc.top, nullptr);
    LineTo(hdc, rc.right - 1, rc.bottom - 1);
    LineTo(hdc, rc.left, rc.bottom - 1);
    SelectObject(hdc, op);
    DeleteObject(hi);
    DeleteObject(lo);

    char txt[64] = {};
    GetWindowTextA(dis->hwndItem, txt, static_cast<int>(sizeof(txt)));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, (isHdr && !isHdrAct) ? kColTextMuted : kColText);
    HGDIOBJ of = SelectObject(hdc, isAccent ? st->fontBold : st->fontUi);
    if (pressed) OffsetRect(&rc, 1, 1);
    if (isHdr) {
        UINT align = DT_LEFT;
        if (dis->CtlID == kIdSortName) {
            rc.left += 8;
        } else if (dis->CtlID == kIdSortSize) {
            rc.right -= 6;
            align = DT_RIGHT;
        } else if (dis->CtlID == kIdSortDate) {
            rc.right -= (GetSystemMetrics(SM_CXVSCROLL) + 8);
            align = DT_RIGHT;
        }
        DrawTextA(hdc, txt, -1, &rc, align | DT_VCENTER | DT_SINGLELINE);
    } else {
        DrawTextA(hdc, txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(hdc, of);
}

static void drawListItem(DialogState* st, const DRAWITEMSTRUCT* dis) {
    if (dis->itemID == static_cast<UINT>(-1)) return;
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    bool sel = (dis->itemState & ODS_SELECTED) != 0;
    COLORREF bg = sel ? kColListSel : ((dis->itemID & 1) ? kColListAlt : kColListBg);
    HBRUSH br = CreateSolidBrush(bg);
    FillRect(hdc, &rc, br);
    DeleteObject(br);

    SetBkMode(hdc, TRANSPARENT);
    if (dis->CtlID == kIdPlaces) {
        if (dis->itemID >= st->places.size()) return;
        const auto& pl = st->places[dis->itemID];
        SetTextColor(hdc, sel ? kColText : (pl.isDrive ? kColTextMuted : kColFolder));
        HGDIOBJ of = SelectObject(hdc, pl.isDrive ? st->fontUi : st->fontBold);
        RECT tr = { rc.left + 8, rc.top, rc.right - 6, rc.bottom };
        DrawTextA(hdc, pl.label.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, of);
        return;
    }

    if (dis->CtlID == kIdFiles) {
        if (dis->itemID >= st->entries.size()) return;
        const auto& fe = st->entries[dis->itemID];
        int dateW = 108;
        int sizeW = 68;
        RECT nameRc = { rc.left + 8, rc.top, std::max<int>(rc.left + 80, rc.right - dateW - sizeW - 8), rc.bottom };
        RECT sizeRc = { nameRc.right + 4, rc.top, nameRc.right + 4 + sizeW, rc.bottom };
        RECT dateRc = { sizeRc.right + 4, rc.top, rc.right - 8, rc.bottom };

        HGDIOBJ of = SelectObject(hdc, fe.isDir ? st->fontBold : st->fontUi);
        if (fe.isDir) {
            SetTextColor(hdc, sel ? kColText : kColFolder);
            std::string dname = "[DIR]  " + fe.name;
            DrawTextA(hdc, dname.c_str(), -1, &nameRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else {
            SetTextColor(hdc, kColText);
            DrawTextA(hdc, fe.name.c_str(), -1, &nameRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(hdc, st->fontUi);
            SetTextColor(hdc, sel ? kColText : kColTextMuted);
            std::string sz = formatSize(fe.size);
            DrawTextA(hdc, sz.c_str(), -1, &sizeRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        if (fe.modTime.wYear > 1970) {
            SelectObject(hdc, st->fontUi);
            SetTextColor(hdc, sel ? kColText : kColTextMuted);
            char dt[32];
            snprintf(dt, sizeof(dt), "%02u/%02u/%04u %02u:%02u",
                     fe.modTime.wDay, fe.modTime.wMonth, fe.modTime.wYear,
                     fe.modTime.wHour, fe.modTime.wMinute);
            DrawTextA(hdc, dt, -1, &dateRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        SelectObject(hdc, of);
    }
}

static LRESULT CALLBACK dlgWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<DialogState*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return 0;
    }
    case WM_ERASEBKGND:
        return 1; // Fully painted in WM_PAINT (prevents white flash on show/resize/close)
    case WM_NCCALCSIZE:
        return 0; // Borderless custom-painted frame with resizing via WM_NCHITTEST
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize.x = 520;
        mmi->ptMinTrackSize.y = 360;
        return 0;
    }
    case WM_SIZE:
        if (st) {
            layoutControls(st);
            RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        if (st && st->brBg) FillRect(hdc, &rc, st->brBg);

        // Title bar gradient (#303238 -> #626675)
        for (int x = 0; x < rc.right; ++x) {
            float t = (rc.right > 1) ? static_cast<float>(x) / static_cast<float>(rc.right - 1) : 0.0f;
            BYTE r = static_cast<BYTE>(GetRValue(kColTitleL) + (GetRValue(kColTitleR) - GetRValue(kColTitleL)) * t);
            BYTE g = static_cast<BYTE>(GetGValue(kColTitleL) + (GetGValue(kColTitleR) - GetGValue(kColTitleL)) * t);
            BYTE b = static_cast<BYTE>(GetBValue(kColTitleL) + (GetBValue(kColTitleR) - GetBValue(kColTitleL)) * t);
            RECT col = { x, 0, x + 1, kTitleH };
            HBRUSH sb = CreateSolidBrush(RGB(r, g, b));
            FillRect(hdc, &col, sb);
            DeleteObject(sb);
        }
        if (st) {
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, kColText);
            HGDIOBJ of = SelectObject(hdc, st->fontBold);
            RECT tr = { 10, 0, rc.right - 28, kTitleH };
            DrawTextA(hdc, st->title.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT xr = { rc.right - 24, 0, rc.right - 2, kTitleH };
            DrawTextA(hdc, "x", -1, &xr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdc, of);
        }

        HPEN bp = CreatePen(PS_SOLID, 1, kColBorder);
        HGDIOBJ op = SelectObject(hdc, bp);
        HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, 0, 0, rc.right, rc.bottom);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(bp);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_NCHITTEST: {
        POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        ScreenToClient(hwnd, &pt);
        RECT rc; GetClientRect(hwnd, &rc);
        constexpr int kGrip = 6;
        bool l = pt.x < kGrip, r = pt.x >= rc.right - kGrip;
        bool t = pt.y < kGrip, b = pt.y >= rc.bottom - kGrip;
        if (b && r) return HTBOTTOMRIGHT;
        if (b && l) return HTBOTTOMLEFT;
        if (t && r) return HTTOPRIGHT;
        if (t && l) return HTTOPLEFT;
        if (r) return HTRIGHT;
        if (l) return HTLEFT;
        if (b) return HTBOTTOM;
        if (t) return HTTOP;
        if (pt.y < kTitleH) {
            if (pt.x >= rc.right - 26) return HTCLIENT;
            return HTCAPTION;
        }
        return HTCLIENT;
    }
    case WM_LBUTTONUP: {
        POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        RECT rc; GetClientRect(hwnd, &rc);
        if (st && pt.y < kTitleH && pt.x >= rc.right - 26) {
            st->result = Result::Cancelled;
            st->done = true;
            return 0;
        }
        break;
    }
    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kColText);
        return reinterpret_cast<LRESULT>(st ? st->brBg : GetStockObject(NULL_BRUSH));
    }
    case WM_CTLCOLOREDIT: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkColor(hdc, kColEditBg);
        SetTextColor(hdc, kColText);
        return reinterpret_cast<LRESULT>(st ? st->brEditBg : GetStockObject(BLACK_BRUSH));
    }
    case WM_CTLCOLORLISTBOX: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkColor(hdc, kColListBg);
        SetTextColor(hdc, kColText);
        return reinterpret_cast<LRESULT>(st ? st->brListBg : GetStockObject(BLACK_BRUSH));
    }
    case WM_DRAWITEM: {
        if (!st) break;
        auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (dis->CtlType == ODT_BUTTON) {
            drawOwnerButton(st, dis);
            return TRUE;
        }
        if (dis->CtlType == ODT_LISTBOX) {
            drawListItem(st, dis);
            return TRUE;
        }
        if (dis->CtlType == ODT_COMBOBOX && dis->CtlID == kIdCmbType) {
            HDC hdc = dis->hDC;
            RECT rc = dis->rcItem;
            bool sel = (dis->itemState & ODS_SELECTED) != 0;
            HBRUSH br = CreateSolidBrush(sel ? kColListSel : kColEditBg);
            FillRect(hdc, &rc, br);
            DeleteObject(br);
            if (dis->itemID != static_cast<UINT>(-1) && dis->itemID < st->filters.size()) {
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, kColText);
                HGDIOBJ of = SelectObject(hdc, st->fontUi);
                RECT tr = { rc.left + 6, rc.top, rc.right - 6, rc.bottom };
                DrawTextA(hdc, st->filters[dis->itemID].label.c_str(), -1, &tr,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(hdc, of);
            }
            return TRUE;
        }
        break;
    }
    case WM_COMMAND: {
        if (!st) break;
        int id   = LOWORD(wParam);
        int code = HIWORD(wParam);
        if (id == kIdBtnCanc) {
            st->result = Result::Cancelled;
            st->done = true;
            return 0;
        }
        if (id == kIdBtnWin) {
            st->result = Result::FallbackWindows;
            st->done = true;
            return 0;
        }
        if (id == kIdBtnOk) {
            confirmSelection(st);
            return 0;
        }
        if (id == kIdBtnUp) {
            navigateTo(st, parentDir(st->curDir));
            return 0;
        }
        if (id == kIdBtnBack) {
            if (!st->history.empty()) {
                std::string prev = st->history.back();
                st->history.pop_back();
                navigateTo(st, prev, false);
            }
            return 0;
        }
        if (id == kIdSortName || id == kIdSortSize || id == kIdSortDate) {
            SortCol clicked = (id == kIdSortName) ? SortCol::Name
                            : (id == kIdSortSize) ? SortCol::Size
                                                  : SortCol::Date;
            if (st->sortCol == clicked) {
                st->sortAsc = !st->sortAsc;
            } else {
                st->sortCol = clicked;
                // Name defaults A-Z; Date defaults newest-first; Size defaults largest-first
                st->sortAsc = (clicked == SortCol::Name);
            }
            saveSortPref(st->sortCol, st->sortAsc);
            updateSortHeaders(st);
            populateFileList(st);
            return 0;
        }
        if (id == kIdEditFind && code == EN_CHANGE) {
            char fbuf[128] = {};
            GetDlgItemTextA(hwnd, kIdEditFind, fbuf, static_cast<int>(sizeof(fbuf)));
            st->searchText = fbuf;
            populateFileList(st);
            return 0;
        }
        if (id == kIdCmbType && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageA(GetDlgItem(hwnd, kIdCmbType), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < static_cast<int>(st->filters.size())) {
                st->filterIdx = sel;
                populateFileList(st);
            }
            return 0;
        }
        if (id == kIdPlaces && code == LBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageA(GetDlgItem(hwnd, kIdPlaces), LB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < static_cast<int>(st->places.size())) {
                navigateTo(st, st->places[sel].path);
            }
            return 0;
        }
        if (id == kIdFiles) {
            int sel = static_cast<int>(SendMessageA(GetDlgItem(hwnd, kIdFiles), LB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < static_cast<int>(st->entries.size())) {
                if (code == LBN_SELCHANGE && !st->entries[sel].isDir) {
                    SetDlgItemTextA(hwnd, kIdEditName, st->entries[sel].name.c_str());
                } else if (code == LBN_DBLCLK) {
                    if (st->entries[sel].isDir) {
                        navigateTo(st, joinPath(st->curDir, st->entries[sel].name));
                    } else {
                        SetDlgItemTextA(hwnd, kIdEditName, st->entries[sel].name.c_str());
                        confirmSelection(st);
                    }
                }
            }
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        if (st) { st->result = Result::Cancelled; st->done = true; }
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static Result showThemedFileDialog(LPOPENFILENAMEA lpofn,
                                   bool isSave,
                                   const std::string& initialDir,
                                   const std::vector<QuickPlace>& customPlaces) {
    if (!lpofn) return Result::FallbackWindows;

    loadSortPref();
    DialogState st;
    st.ofn     = lpofn;
    st.isSave  = isSave;
    st.sortCol = g_savedSortCol;
    st.sortAsc = g_savedSortAsc;
    st.title  = (lpofn->lpstrTitle && lpofn->lpstrTitle[0])
                    ? lpofn->lpstrTitle
                    : (isSave ? "Save File" : "Open File");
    st.filters = parseFilters(lpofn->lpstrFilter);
    if (lpofn->nFilterIndex >= 1 && lpofn->nFilterIndex <= st.filters.size()) {
        st.filterIdx = static_cast<int>(lpofn->nFilterIndex - 1);
    }

    // Resolve initial directory & pre-filled filename
    std::string initFileName;
    if (lpofn->lpstrFile && lpofn->lpstrFile[0]) {
        std::string f(lpofn->lpstrFile);
        size_t sl = f.find_last_of("\\/");
        if (sl != std::string::npos) {
            std::string fdir = f.substr(0, sl);
            if (dirExists(fdir)) st.curDir = normalizeDir(fdir);
            initFileName = f.substr(sl + 1);
        } else {
            initFileName = f;
        }
    }
    if (st.curDir.empty() && !initialDir.empty() && dirExists(initialDir)) {
        st.curDir = normalizeDir(initialDir);
    }
    if (st.curDir.empty() && lpofn->lpstrInitialDir && dirExists(lpofn->lpstrInitialDir)) {
        st.curDir = normalizeDir(lpofn->lpstrInitialDir);
    }
    if (st.curDir.empty()) {
        char cwd[MAX_PATH * 2] = {};
        if (GetCurrentDirectoryA(static_cast<DWORD>(sizeof(cwd)), cwd) > 0) {
            st.curDir = normalizeDir(cwd);
        } else {
            st.curDir = "C:\\";
        }
    }

    // Build quick-jump sidebar: custom Default Folders -> Desktop/Documents/Downloads -> Drives
    for (const auto& cp : customPlaces) {
        if (dirExists(cp.path)) st.places.push_back(cp);
    }
    auto addSpecial = [&](int csidl, const char* lbl) {
        char p[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathA(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, p)) && dirExists(p)) {
            st.places.push_back({ lbl, normalizeDir(p), false });
        }
    };
    addSpecial(CSIDL_DESKTOPDIRECTORY, "Desktop");
    addSpecial(CSIDL_PERSONAL,         "Documents");
    {
        char prof[MAX_PATH] = {};
        if (GetEnvironmentVariableA("USERPROFILE", prof, MAX_PATH) > 0) {
            std::string dl = std::string(prof) + "\\Downloads";
            if (dirExists(dl)) st.places.push_back({ "Downloads", normalizeDir(dl), false });
        }
    }
    DWORD drives = GetLogicalDrives();
    for (int d = 0; d < 26; ++d) {
        if ((drives & (1u << d)) == 0) continue;
        char root[4] = { static_cast<char>('A' + d), ':', '\\', '\0' };
        UINT dt = GetDriveTypeA(root);
        if (dt == DRIVE_FIXED || dt == DRIVE_REMOVABLE || dt == DRIVE_REMOTE) {
            char lbl[16];
            snprintf(lbl, sizeof(lbl), "Drive (%c:)", 'A' + d);
            st.places.push_back({ lbl, root, true });
        }
    }

    st.fontUi     = CreateFontA(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    st.fontBold   = CreateFontA(-11, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    st.brBg       = CreateSolidBrush(kColBg);
    st.brListBg   = CreateSolidBrush(kColListBg);
    st.brEditBg   = CreateSolidBrush(kColEditBg);
    st.brBtnFace  = CreateSolidBrush(kColBtnFace);
    st.brBtnHot   = CreateSolidBrush(kColBtnHot);
    st.brAccent   = CreateSolidBrush(kColAccent);
    st.brAccentHi = CreateSolidBrush(kColAccentHi);

    WNDCLASSA wc = {};
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = dlgWndProc;
    wc.hInstance     = GetModuleHandleA(nullptr);
    wc.hCursor       = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = "ReEndoThemedFileDlg";
    RegisterClassA(&wc);

    HWND owner = (lpofn->hwndOwner && IsWindow(lpofn->hwndOwner)) ? lpofn->hwndOwner : GetActiveWindow();
    if (owner && IsWindow(owner)) {
        HWND root = GetAncestor(owner, GA_ROOT);
        if (root && IsWindow(root)) owner = root;
    }
    int dlgW = 700, dlgH = 460;
    int x = 160, y = 120;
    if (owner && IsWindow(owner)) {
        RECT orc;
        if (GetWindowRect(owner, &orc)) {
            x = orc.left + ((orc.right - orc.left) - dlgW) / 2;
            y = orc.top  + ((orc.bottom - orc.top) - dlgH) / 2;
        }
    }
    if (x < 20) x = 20;
    if (y < 20) y = 20;

    st.hwnd = CreateWindowExA(0, "ReEndoThemedFileDlg", st.title.c_str(),
                              WS_POPUP | WS_CLIPCHILDREN,
                              x, y, dlgW, dlgH, owner, nullptr, wc.hInstance, &st);
    if (!st.hwnd) {
        DeleteObject(st.fontUi); DeleteObject(st.fontBold);
        DeleteObject(st.brBg); DeleteObject(st.brListBg); DeleteObject(st.brEditBg);
        DeleteObject(st.brBtnFace); DeleteObject(st.brBtnHot); DeleteObject(st.brAccent); DeleteObject(st.brAccentHi);
        return Result::FallbackWindows;
    }

    auto mk = [&](const char* cls, const char* txt, DWORD style, DWORD exStyle, int id) -> HWND {
        HWND h = CreateWindowExA(exStyle, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                 0, 0, 10, 10, st.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                 wc.hInstance, nullptr);
        if (h) SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(st.fontUi), TRUE);
        return h;
    };

    mk("BUTTON",   "<",          BS_OWNERDRAW, 0, kIdBtnBack);
    mk("BUTTON",   "Up",         BS_OWNERDRAW, 0, kIdBtnUp);
    mk("STATIC",   "Path:",      SS_CENTERIMAGE, 0, kIdLblPath);
    mk("EDIT",     "",           ES_AUTOHSCROLL | WS_BORDER, 0, kIdEditPath);
    mk("STATIC",   "Find:",      SS_CENTERIMAGE | SS_RIGHT, 0, kIdLblFind);
    mk("EDIT",     "",           ES_AUTOHSCROLL | WS_BORDER, 0, kIdEditFind);

    mk("BUTTON",   "Name",          BS_OWNERDRAW, 0, kIdSortName);
    mk("BUTTON",   "Size",          BS_OWNERDRAW, 0, kIdSortSize);
    mk("BUTTON",   "Date modified", BS_OWNERDRAW, 0, kIdSortDate);

    HWND hFiles = mk("LISTBOX", "", LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER, 0, kIdFiles);
    SendMessageA(hFiles, LB_SETITEMHEIGHT, 0, 20);

    mk("STATIC",   "File name:", SS_CENTERIMAGE, 0, kIdLblName);
    mk("EDIT",     initFileName.c_str(), ES_AUTOHSCROLL | WS_BORDER, 0, kIdEditName);
    mk("STATIC",   "File type:", SS_CENTERIMAGE, 0, kIdLblType);
    HWND hCmb = mk("COMBOBOX", "", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL, 0, kIdCmbType);
    SendMessageA(hCmb, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 16);
    SendMessageA(hCmb, CB_SETITEMHEIGHT, 0, 18);
    for (const auto& fs : st.filters) {
        SendMessageA(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(fs.label.c_str()));
    }
    SendMessageA(hCmb, CB_SETCURSEL, static_cast<WPARAM>(st.filterIdx), 0);

    mk("BUTTON", "Windows...",             BS_OWNERDRAW, 0, kIdBtnWin);
    mk("BUTTON", isSave ? "Save" : "Open", BS_OWNERDRAW, 0, kIdBtnOk);
    mk("BUTTON", "Cancel",                 BS_OWNERDRAW, 0, kIdBtnCanc);

    layoutControls(&st);
    updateSortHeaders(&st);
    populateFileList(&st);

    bool ownerWasEnabled = false;
    if (owner && IsWindow(owner) && IsWindowEnabled(owner)) {
        ownerWasEnabled = true;
        EnableWindow(owner, FALSE);
    }

    ShowWindow(st.hwnd, SW_SHOW);
    SetForegroundWindow(st.hwnd);
    if (isSave) {
        HWND hName = GetDlgItem(st.hwnd, kIdEditName);
        SetFocus(hName);
        SendMessageA(hName, EM_SETSEL, 0, -1);
    } else {
        SetFocus(GetDlgItem(st.hwnd, kIdEditFind));
    }

    MSG msg = {};
    while (!st.done && GetMessageA(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_ESCAPE) {
                st.result = Result::Cancelled;
                st.done = true;
                continue;
            }
            if (msg.wParam == VK_RETURN) {
                HWND focus = GetFocus();
                if (focus == GetDlgItem(st.hwnd, kIdEditPath)) {
                    char pbuf[MAX_PATH * 2] = {};
                    GetDlgItemTextA(st.hwnd, kIdEditPath, pbuf, static_cast<int>(sizeof(pbuf)));
                    if (dirExists(pbuf)) navigateTo(&st, pbuf);
                    continue;
                }
                confirmSelection(&st);
                continue;
            }
            if (msg.wParam == VK_BACK && GetFocus() == hFiles) {
                navigateTo(&st, parentDir(st.curDir));
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    // IMPORTANT Win32 modal rule: re-enable AND activate the GA_ROOT owner BEFORE
    // destroying the dialog so Windows never falls through to a window behind Endorphin!
    if (ownerWasEnabled && owner && IsWindow(owner)) {
        EnableWindow(owner, TRUE);
    }
    if (owner && IsWindow(owner)) {
        SetActiveWindow(owner);
    }
    DestroyWindow(st.hwnd);

    DeleteObject(st.fontUi); DeleteObject(st.fontBold);
    DeleteObject(st.brBg); DeleteObject(st.brListBg); DeleteObject(st.brEditBg);
    DeleteObject(st.brBtnFace); DeleteObject(st.brBtnHot); DeleteObject(st.brAccent); DeleteObject(st.brAccentHi);

    if (st.result == Result::Confirmed && lpofn->lpstrFile && lpofn->nMaxFile > 1) {
        if (st.resultPath.size() + 1 > lpofn->nMaxFile) {
            return Result::Cancelled;
        }
        memcpy(lpofn->lpstrFile, st.resultPath.c_str(), st.resultPath.size() + 1);
        size_t sl = st.resultPath.find_last_of("\\/");
        lpofn->nFileOffset = (sl != std::string::npos) ? static_cast<WORD>(sl + 1) : 0;
        size_t dt = st.resultPath.find_last_of('.');
        lpofn->nFileExtension = (dt != std::string::npos && dt > lpofn->nFileOffset)
                                    ? static_cast<WORD>(dt + 1) : 0;
        lpofn->nFilterIndex = static_cast<DWORD>(st.filterIdx + 1);
    }
    return st.result;
}

// ============================================================================
// Automatic #626675 Dark Slate Theme for Endorphin's native #32770 MFC Dialogs
// (Load Pose, Reload Character, Export Options, Display Options, etc.)
// ============================================================================
static HHOOK  g_dlgCbtHook    = nullptr;
static HBRUSH g_dlgBrBg       = nullptr;
static HBRUSH g_dlgBrEdit     = nullptr;
static HBRUSH g_dlgBrList     = nullptr;

typedef HRESULT (WINAPI *FnDwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
typedef HRESULT (WINAPI *FnSetWindowTheme)(HWND, LPCWSTR, LPCWSTR);

static void rebrandDialogTitle(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    char title[256] = {};
    int len = GetWindowTextA(hwnd, title, static_cast<int>(sizeof(title)));
    if (len <= 0) return;

    std::string low(title, static_cast<size_t>(len));
    for (char& c : low) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (low.find("reendorphin") != std::string::npos) return;

    if (low == "endorphin" ||
        low.find("endorphin 2.7") != std::string::npos ||
        low.find("endorphin learning edition") != std::string::npos ||
        low.find("endorphin - naturalmotion") != std::string::npos) {
        SetWindowTextA(hwnd, "ReEndorphin");
    }
}

static void applyDarkTitleBar(HWND hwnd) {
    static FnDwmSetWindowAttribute pfnDwm = nullptr;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        HMODULE hDwm = LoadLibraryA("dwmapi.dll");
        if (hDwm) pfnDwm = reinterpret_cast<FnDwmSetWindowAttribute>(GetProcAddress(hDwm, "DwmSetWindowAttribute"));
    }
    if (pfnDwm && hwnd) {
        BOOL dark = TRUE;
        pfnDwm(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
        COLORREF captionCol = kColTitleL;
        pfnDwm(hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &captionCol, sizeof(captionCol));
        COLORREF textCol = kColText;
        pfnDwm(hwnd, 36 /*DWMWA_TEXT_COLOR*/, &textCol, sizeof(textCol));
    }
    rebrandDialogTitle(hwnd);
}

static LRESULT CALLBACK themedPushBtnProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC orig = reinterpret_cast<WNDPROC>(GetPropA(hwnd, "ReEndoOrigBtnProc"));
    if (!orig) return DefWindowProcA(hwnd, msg, wParam, lParam);

    if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "ReEndoOrigBtnProc");
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
        return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        DWORD st = static_cast<DWORD>(SendMessageA(hwnd, BM_GETSTATE, 0, 0));
        bool pressed  = (st & BST_PUSHED) != 0;
        bool isDef    = (GetWindowLongA(hwnd, GWL_STYLE) & BS_TYPEMASK) == BS_DEFPUSHBUTTON;
        bool disabled = !IsWindowEnabled(hwnd);

        COLORREF face = disabled ? kColListBg
                      : (isDef   ? (pressed ? kColAccentHi : kColAccent)
                                 : (pressed ? kColBtnHot   : kColBtnFace));
        HBRUSH br = CreateSolidBrush(face);
        FillRect(hdc, &rc, br);
        DeleteObject(br);

        HPEN hi = CreatePen(PS_SOLID, 1, pressed ? kColBevelLo : kColBevelHi);
        HPEN lo = CreatePen(PS_SOLID, 1, pressed ? kColBevelHi : kColBevelLo);
        HGDIOBJ op = SelectObject(hdc, hi);
        MoveToEx(hdc, rc.left, rc.bottom - 1, nullptr);
        LineTo(hdc, rc.left, rc.top);
        LineTo(hdc, rc.right - 1, rc.top);
        SelectObject(hdc, lo);
        MoveToEx(hdc, rc.right - 1, rc.top, nullptr);
        LineTo(hdc, rc.right - 1, rc.bottom - 1);
        LineTo(hdc, rc.left, rc.bottom - 1);
        SelectObject(hdc, op);
        DeleteObject(hi);
        DeleteObject(lo);

        char txt[128] = {};
        GetWindowTextA(hwnd, txt, static_cast<int>(sizeof(txt)));
        HFONT hf = reinterpret_cast<HFONT>(SendMessageA(hwnd, WM_GETFONT, 0, 0));
        HGDIOBJ of = hf ? SelectObject(hdc, hf) : nullptr;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, disabled ? kColTextMuted : kColText);
        if (pressed) OffsetRect(&rc, 1, 1);
        DrawTextA(hdc, txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (of) SelectObject(hdc, of);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ENABLE || msg == WM_SETFOCUS || msg == WM_KILLFOCUS ||
        msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP ||
        msg == 0x00F3 /*BM_SETSTATE*/ || msg == 0x00F4 /*BM_SETSTYLE*/) {
        LRESULT r = CallWindowProcA(orig, hwnd, msg, wParam, lParam);
        InvalidateRect(hwnd, nullptr, FALSE);
        UpdateWindow(hwnd);
        return r;
    }
    return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK themedTabCtrlProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC orig = reinterpret_cast<WNDPROC>(GetPropA(hwnd, "ReEndoOrigTabProc"));
    if (!orig) return DefWindowProcA(hwnd, msg, wParam, lParam);

    if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "ReEndoOrigTabProc");
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
        return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, g_dlgBrBg);

        int cnt = static_cast<int>(SendMessageA(hwnd, 0x1304 /*TCM_GETITEMCOUNT*/, 0, 0));
        int sel = static_cast<int>(SendMessageA(hwnd, 0x130B /*TCM_GETCURSEL*/, 0, 0));
        RECT bodyRc = rc;
        SendMessageA(hwnd, 0x1328 /*TCM_ADJUSTRECT*/, FALSE, reinterpret_cast<LPARAM>(&bodyRc));

        // Clean border around tab body
        HPEN penBdr = CreatePen(PS_SOLID, 1, kColBorder);
        HGDIOBJ oldP = SelectObject(hdc, penBdr);
        HGDIOBJ oldB = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, rc.left, std::max<int>(0, bodyRc.top - 2), rc.right, rc.bottom);
        SelectObject(hdc, oldB);
        SelectObject(hdc, oldP);
        DeleteObject(penBdr);

        HFONT hf = reinterpret_cast<HFONT>(SendMessageA(hwnd, WM_GETFONT, 0, 0));
        HGDIOBJ oldF = hf ? SelectObject(hdc, hf) : nullptr;
        SetBkMode(hdc, TRANSPARENT);

        for (int i = 0; i < cnt; ++i) {
            RECT tr = {};
            if (!SendMessageA(hwnd, 0x130A /*TCM_GETITEMRECT*/, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&tr)))
                continue;
            bool isSel = (i == sel);
            if (isSel) tr.bottom += 2;
            HBRUSH tb = CreateSolidBrush(isSel ? kColBg : kColListBg);
            FillRect(hdc, &tr, tb);
            DeleteObject(tb);

            HPEN pHi = CreatePen(PS_SOLID, 1, isSel ? kColBevelHi : kColBorder);
            HPEN pLo = CreatePen(PS_SOLID, 1, kColBevelLo);
            HGDIOBJ op = SelectObject(hdc, pHi);
            MoveToEx(hdc, tr.left, tr.bottom - 1, nullptr);
            LineTo(hdc, tr.left, tr.top);
            LineTo(hdc, tr.right - 1, tr.top);
            SelectObject(hdc, pLo);
            LineTo(hdc, tr.right - 1, tr.bottom - 1);
            SelectObject(hdc, op);
            DeleteObject(pHi);
            DeleteObject(pLo);

            char label[64] = {};
            struct RawTcItemA { UINT mask; DWORD dwState; DWORD dwStateMask; LPSTR pszText; int cchTextMax; int iImage; LPARAM lParam; };
            RawTcItemA tci = {};
            tci.mask = 0x0001 /*TCIF_TEXT*/;
            tci.pszText = label;
            tci.cchTextMax = static_cast<int>(sizeof(label));
            SendMessageA(hwnd, 0x1305 /*TCM_GETITEMA*/, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&tci));
            SetTextColor(hdc, isSel ? kColText : kColTextMuted);
            DrawTextA(hdc, label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (oldF) SelectObject(hdc, oldF);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK themedHeaderCtrlProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC orig = reinterpret_cast<WNDPROC>(GetPropA(hwnd, "ReEndoOrigHdrProc"));
    if (!orig) return DefWindowProcA(hwnd, msg, wParam, lParam);

    if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "ReEndoOrigHdrProc");
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
        return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        HBRUSH bgBr = CreateSolidBrush(kColBtnFace);
        FillRect(hdc, &rc, bgBr);
        DeleteObject(bgBr);

        int cnt = static_cast<int>(SendMessageA(hwnd, 0x1200 /*HDM_GETITEMCOUNT*/, 0, 0));
        HFONT hf = reinterpret_cast<HFONT>(SendMessageA(hwnd, WM_GETFONT, 0, 0));
        HGDIOBJ oldF = hf ? SelectObject(hdc, hf) : nullptr;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kColText);

        HPEN pHi = CreatePen(PS_SOLID, 1, kColBevelHi);
        HPEN pLo = CreatePen(PS_SOLID, 1, kColBevelLo);

        for (int i = 0; i < cnt; ++i) {
            RECT ir = {};
            if (!SendMessageA(hwnd, 0x1207 /*HDM_GETITEMRECT*/, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&ir)))
                continue;
            HGDIOBJ op = SelectObject(hdc, pHi);
            MoveToEx(hdc, ir.left, ir.bottom - 1, nullptr);
            LineTo(hdc, ir.left, ir.top);
            LineTo(hdc, ir.right - 1, ir.top);
            SelectObject(hdc, pLo);
            MoveToEx(hdc, ir.right - 1, ir.top, nullptr);
            LineTo(hdc, ir.right - 1, ir.bottom - 1);
            LineTo(hdc, ir.left, ir.bottom - 1);
            SelectObject(hdc, op);

            char label[128] = {};
            struct RawHdItemA {
                UINT mask; int cxy; LPSTR pszText; HBITMAP hbm; int cchTextMax;
                int fmt; LPARAM lParam; int iImage; int iOrder; UINT type; void* pvFilter; UINT state;
            };
            RawHdItemA hdi = {};
            hdi.mask = 0x0002 /*HDI_TEXT*/;
            hdi.pszText = label;
            hdi.cchTextMax = static_cast<int>(sizeof(label));
            SendMessageA(hwnd, 0x1203 /*HDM_GETITEMA*/, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&hdi));

            RECT tr = ir;
            tr.left += 5;
            tr.right -= 3;
            DrawTextA(hdc, label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        DeleteObject(pHi);
        DeleteObject(pLo);
        if (oldF) SelectObject(hdc, oldF);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
}

static HICON getReEndoProfileIcon() {
    static HICON s_icon = nullptr;
    static bool s_tried = false;
    if (!s_tried) {
        s_tried = true;
        WCHAR exePath[MAX_PATH * 2] = {};
        DWORD n = GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(MAX_PATH * 2));
        if (n > 0) {
            std::wstring dir(exePath, n);
            size_t sl = dir.find_last_of(L"\\/");
            if (sl != std::string::npos) dir.resize(sl + 1);
            std::wstring icoPath = dir + L"ReEndo.ico";
            s_icon = reinterpret_cast<HICON>(LoadImageW(nullptr, icoPath.c_str(), IMAGE_ICON, 32, 32, LR_LOADFROMFILE));
        }
    }
    return s_icon;
}

static LRESULT CALLBACK reEndoProfileListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC orig = reinterpret_cast<WNDPROC>(GetPropA(hwnd, "ReEndoOrigProfLvProc"));
    if (!orig) return DefWindowProcA(hwnd, msg, wParam, lParam);

    if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "ReEndoOrigProfLvProc");
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
        return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        HBRUSH bgBr = CreateSolidBrush(kColListBg);
        FillRect(hdc, &rc, bgBr);
        DeleteObject(bgBr);

        // Center the single ReEndorphin profile badge horizontally & vertically in the box
        const int iconSize = 32;
        const int labelW   = 96;
        const int labelH   = 20;
        const int gapY     = 6;
        const int totalH   = iconSize + gapY + labelH;
        const int startY   = std::max<int>(4, (rc.bottom - rc.top - totalH) / 2);
        const int centerX  = (rc.left + rc.right) / 2;
        const int iconX    = centerX - iconSize / 2;
        const int iconY    = rc.top + startY;

        HICON ico = getReEndoProfileIcon();
        if (ico) {
            DrawIconEx(hdc, iconX, iconY, ico, iconSize, iconSize, 0, nullptr, DI_NORMAL);
        }

        UINT st = static_cast<UINT>(SendMessageA(hwnd, 0x102C /*LVM_GETITEMSTATE*/, 0, 0x0002 /*LVIS_SELECTED*/));
        bool selected = (st & 0x0002) != 0;

        HFONT hf = reinterpret_cast<HFONT>(SendMessageA(hwnd, WM_GETFONT, 0, 0));
        HGDIOBJ oldF = hf ? SelectObject(hdc, hf) : nullptr;
        RECT txtRc = { centerX - labelW / 2, iconY + iconSize + gapY, centerX + labelW / 2, iconY + iconSize + gapY + labelH };
        if (selected) {
            HBRUSH selBr = CreateSolidBrush(kColAccent);
            FillRect(hdc, &txtRc, selBr);
            DeleteObject(selBr);
        }
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kColText);
        DrawTextA(hdc, "ReEndorphin", -1, &txtRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (oldF) SelectObject(hdc, oldF);

        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        LRESULT r = CallWindowProcA(orig, hwnd, msg, wParam, lParam);
        InvalidateRect(hwnd, nullptr, FALSE);
        return r;
    }
    return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
}

static void customizeKeyboardProfilesListView(HWND lv) {
    HWND parent = GetParent(lv);
    if (!parent) return;
    char dlgTitle[64] = {};
    GetWindowTextA(parent, dlgTitle, static_cast<int>(sizeof(dlgTitle)));
    if (_stricmp(dlgTitle, "Keyboard Options") != 0) return;

    struct RawLvItemA {
        UINT mask; int iItem; int iSubItem; UINT state; UINT stateMask;
        LPSTR pszText; int cchTextMax; int iImage; LPARAM lParam; int iIndent;
    };

    int cnt = static_cast<int>(SendMessageA(lv, 0x1004 /*LVM_GETITEMCOUNT*/, 0, 0));
    if (cnt > 1) {
        int userIdx = -1;
        for (int i = 0; i < cnt; ++i) {
            char txt[128] = {};
            RawLvItemA lvi = {};
            lvi.iSubItem = 0;
            lvi.pszText = txt;
            lvi.cchTextMax = static_cast<int>(sizeof(txt));
            SendMessageA(lv, 0x102D /*LVM_GETITEMTEXTA*/, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&lvi));
            if (strstr(txt, "User-Defined") != nullptr) {
                userIdx = i;
                break;
            }
        }
        if (userIdx >= 0) {
            // Select User-Defined first so HotkeyDialog activates it & unlocks Edit Hotkey...
            RawLvItemA sel = {};
            sel.stateMask = 0x0003 /*LVIS_FOCUSED | LVIS_SELECTED*/;
            sel.state     = 0x0003;
            SendMessageA(lv, 0x102B /*LVM_SETITEMSTATE*/, static_cast<WPARAM>(userIdx), reinterpret_cast<LPARAM>(&sel));

            // Remove all other profiles (endorphin Standard, 3ds max, Maya, SOFTIMAGE|XSI)
            for (int i = cnt - 1; i >= 0; --i) {
                if (i != userIdx) {
                    SendMessageA(lv, 0x1008 /*LVM_DELETEITEM*/, static_cast<WPARAM>(i), 0);
                }
            }
            // Keep item 0 selected
            SendMessageA(lv, 0x102B /*LVM_SETITEMSTATE*/, 0, reinterpret_cast<LPARAM>(&sel));
        }
    }

    if (!GetPropA(lv, "ReEndoOrigProfLvProc")) {
        WNDPROC prev = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(lv, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&reEndoProfileListProc)));
        if (prev) SetPropA(lv, "ReEndoOrigProfLvProc", reinterpret_cast<HANDLE>(prev));
    }
    InvalidateRect(lv, nullptr, TRUE);
}

static LRESULT CALLBACK themedStdDlgSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

static BOOL CALLBACK themeChildControlsProc(HWND child, LPARAM /*lp*/) {
    static FnSetWindowTheme pfnTheme = nullptr;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        HMODULE hUx = LoadLibraryA("uxtheme.dll");
        if (hUx) pfnTheme = reinterpret_cast<FnSetWindowTheme>(GetProcAddress(hUx, "SetWindowTheme"));
    }

    char cls[32] = {};
    GetClassNameA(child, cls, static_cast<int>(sizeof(cls)));
    if (_stricmp(cls, "Button") == 0) {
        DWORD bs = static_cast<DWORD>(GetWindowLongA(child, GWL_STYLE)) & BS_TYPEMASK;
        if (bs == BS_CHECKBOX || bs == BS_AUTOCHECKBOX || bs == BS_3STATE || bs == BS_AUTO3STATE ||
            bs == BS_RADIOBUTTON || bs == BS_AUTORADIOBUTTON || bs == BS_GROUPBOX) {
            if (pfnTheme) pfnTheme(child, L"", L"");
        } else if (bs == BS_PUSHBUTTON || bs == BS_DEFPUSHBUTTON) {
            if (!GetPropA(child, "ReEndoOrigBtnProc")) {
                WNDPROC prev = reinterpret_cast<WNDPROC>(
                    SetWindowLongPtrA(child, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&themedPushBtnProc)));
                if (prev) SetPropA(child, "ReEndoOrigBtnProc", reinterpret_cast<HANDLE>(prev));
            }
        }
    } else if (_stricmp(cls, "SysTabControl32") == 0) {
        if (pfnTheme) pfnTheme(child, L"", L"");
        if (!GetPropA(child, "ReEndoOrigTabProc")) {
            WNDPROC prev = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrA(child, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&themedTabCtrlProc)));
            if (prev) SetPropA(child, "ReEndoOrigTabProc", reinterpret_cast<HANDLE>(prev));
        }
    } else if (_stricmp(cls, "SysTreeView32") == 0) {
        if (pfnTheme) pfnTheme(child, L"", L"");
        SendMessageA(child, 0x111D /*TVM_SETBKCOLOR*/,   0, static_cast<LPARAM>(kColListBg));
        SendMessageA(child, 0x111E /*TVM_SETTEXTCOLOR*/, 0, static_cast<LPARAM>(kColText));
        SendMessageA(child, 0x1128 /*TVM_SETLINECOLOR*/, 0, static_cast<LPARAM>(kColBevelHi));
    } else if (_stricmp(cls, "SysListView32") == 0) {
        if (pfnTheme) pfnTheme(child, L"DarkMode_Explorer", nullptr);
        SendMessageA(child, 0x1001 /*LVM_SETBKCOLOR*/,     0, static_cast<LPARAM>(kColListBg));
        SendMessageA(child, 0x1026 /*LVM_SETTEXTBKCOLOR*/, 0, static_cast<LPARAM>(kColListBg));
        SendMessageA(child, 0x1024 /*LVM_SETTEXTCOLOR*/,   0, static_cast<LPARAM>(kColText));
        if ((GetWindowLongA(child, GWL_STYLE) & 0x0003 /*LVS_TYPEMASK*/) == 0) {
            customizeKeyboardProfilesListView(child);
        }
        HWND hHdr = reinterpret_cast<HWND>(SendMessageA(child, 0x101F /*LVM_GETHEADER*/, 0, 0));
        if (hHdr && IsWindow(hHdr) && !GetPropA(hHdr, "ReEndoOrigHdrProc")) {
            if (pfnTheme) pfnTheme(hHdr, L"", L"");
            WNDPROC prev = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrA(hHdr, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&themedHeaderCtrlProc)));
            if (prev) SetPropA(hHdr, "ReEndoOrigHdrProc", reinterpret_cast<HANDLE>(prev));
        }
    } else if (_stricmp(cls, "SysHeader32") == 0) {
        if (!GetPropA(child, "ReEndoOrigHdrProc")) {
            if (pfnTheme) pfnTheme(child, L"", L"");
            WNDPROC prev = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrA(child, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&themedHeaderCtrlProc)));
            if (prev) SetPropA(child, "ReEndoOrigHdrProc", reinterpret_cast<HANDLE>(prev));
        }
    } else if (_stricmp(cls, "#32770") == 0) {
        if (!GetPropA(child, "ReEndoOrigDlgProc")) {
            if (!g_dlgBrBg)   g_dlgBrBg   = CreateSolidBrush(kColBg);
            if (!g_dlgBrEdit) g_dlgBrEdit = CreateSolidBrush(kColEditBg);
            if (!g_dlgBrList) g_dlgBrList = CreateSolidBrush(kColListBg);
            WNDPROC prev = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrA(child, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&themedStdDlgSubclassProc)));
            if (prev) SetPropA(child, "ReEndoOrigDlgProc", reinterpret_cast<HANDLE>(prev));
        }
    } else if (_stricmp(cls, "Edit") == 0 || _stricmp(cls, "ComboBox") == 0 ||
               _stricmp(cls, "ListBox") == 0) {
        if (pfnTheme) pfnTheme(child, L"DarkMode_CFD", nullptr);
    }
    return TRUE;
}

static constexpr int  kIdChooseColorHexLabel = 0x7F00;
static constexpr int  kIdChooseColorHexEdit  = 0x7F01;
static constexpr UINT_PTR kTimerChooseColorHex = 0x7F10;

static bool parseHexColorText(const char* raw, int& outR, int& outG, int& outB) {
    if (!raw) return false;
    while (*raw == ' ' || *raw == '\t') ++raw;
    if (*raw == '#') ++raw;
    char hex[8] = {};
    int n = 0;
    while (*raw && n < 7) {
        char c = *raw++;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) {
            hex[n++] = c;
        } else {
            return false;
        }
    }
    auto val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        return 10 + (c - 'A');
    };
    if (n == 6) {
        outR = (val(hex[0]) << 4) | val(hex[1]);
        outG = (val(hex[2]) << 4) | val(hex[3]);
        outB = (val(hex[4]) << 4) | val(hex[5]);
        return true;
    }
    if (n == 3) {
        outR = val(hex[0]) * 17;
        outG = val(hex[1]) * 17;
        outB = val(hex[2]) * 17;
        return true;
    }
    return false;
}

static void syncChooseColorHexFromRgb(HWND hwnd, bool force) {
    HWND hHex = GetDlgItem(hwnd, kIdChooseColorHexEdit);
    if (!hHex || !IsWindow(hHex)) return;
    if (!force && GetFocus() == hHex) return;

    BOOL okR = FALSE, okG = FALSE, okB = FALSE;
    UINT r = GetDlgItemInt(hwnd, 0x02C2, &okR, FALSE);
    UINT g = GetDlgItemInt(hwnd, 0x02C3, &okG, FALSE);
    UINT b = GetDlgItemInt(hwnd, 0x02C4, &okB, FALSE);
    if (!okR || !okG || !okB) return;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;

    DWORD packed = (1u << 24) | (r << 16) | (g << 8) | b;
    DWORD prev = static_cast<DWORD>(reinterpret_cast<uintptr_t>(GetPropA(hwnd, "ReEndoLastRgb")));
    if (!force && packed == prev) return;
    SetPropA(hwnd, "ReEndoLastRgb", reinterpret_cast<HANDLE>(static_cast<uintptr_t>(packed)));

    char buf[16] = {};
    snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
    SetPropA(hwnd, "ReEndoHexSync", reinterpret_cast<HANDLE>(1));
    SetWindowTextA(hHex, buf);
    RemovePropA(hwnd, "ReEndoHexSync");
}

static void attachChooseColorHexControl(HWND hwnd) {
    if (!hwnd || GetDlgItem(hwnd, kIdChooseColorHexEdit) != nullptr) return;
    HWND hRed    = GetDlgItem(hwnd, 0x02C2);
    HWND hGreen  = GetDlgItem(hwnd, 0x02C3);
    HWND hBlue   = GetDlgItem(hwnd, 0x02C4);
    HWND hCancel = GetDlgItem(hwnd, IDCANCEL);
    HWND hDefine = GetDlgItem(hwnd, 0x02CF); // "Define Custom Colours >>"
    if (!hRed || !hGreen || !hBlue || !hCancel) return;

    RECT rcCancel = {}, rcDefine = {};
    GetWindowRect(hCancel, &rcCancel);
    MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT*>(&rcCancel), 2);
    int rightEdge = rcCancel.right + 100;
    if (hDefine) {
        GetWindowRect(hDefine, &rcDefine);
        MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT*>(&rcDefine), 2);
        rightEdge = rcDefine.right;
    }

    int rowY = rcCancel.top;
    int rowH = rcCancel.bottom - rcCancel.top;
    int editH = std::min<int>(rowH, 21);
    int editY = rowY + (rowH - editH) / 2;
    int editW = 66;
    int lblW  = 28;
    int gap   = 3;
    int editX = rightEdge - editW;
    int lblX  = editX - gap - lblW;
    if (lblX < rcCancel.right + 6) {
        lblX  = rcCancel.right + 6;
        editX = lblX + lblW + gap;
        editW = std::max<int>(54, rightEdge - editX);
    }

    HFONT hf = reinterpret_cast<HFONT>(SendMessageA(hRed, WM_GETFONT, 0, 0));
    HWND hLbl = CreateWindowExA(0, "STATIC", "Hex:",
        WS_CHILD | WS_VISIBLE | SS_RIGHT | SS_CENTERIMAGE,
        lblX, editY, lblW, editH, hwnd,
        reinterpret_cast<HMENU>(static_cast<uintptr_t>(kIdChooseColorHexLabel)), nullptr, nullptr);
    HWND hEdit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        editX, editY, editW, editH, hwnd,
        reinterpret_cast<HMENU>(static_cast<uintptr_t>(kIdChooseColorHexEdit)), nullptr, nullptr);
    if (hf) {
        if (hLbl)  SendMessageA(hLbl,  WM_SETFONT, reinterpret_cast<WPARAM>(hf), FALSE);
        if (hEdit) SendMessageA(hEdit, WM_SETFONT, reinterpret_cast<WPARAM>(hf), FALSE);
    }
    if (hEdit) {
        SendMessageA(hEdit, EM_SETLIMITTEXT, 9, 0);
    }
    syncChooseColorHexFromRgb(hwnd, true);
    SetTimer(hwnd, kTimerChooseColorHex, 80, nullptr);
}

static LRESULT CALLBACK themedStdDlgSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC orig = reinterpret_cast<WNDPROC>(GetPropA(hwnd, "ReEndoOrigDlgProc"));
    if (!orig) return DefWindowProcA(hwnd, msg, wParam, lParam);

    if (msg == WM_NCDESTROY) {
        KillTimer(hwnd, kTimerChooseColorHex);
        RemovePropA(hwnd, "ReEndoLastRgb");
        RemovePropA(hwnd, "ReEndoHexSync");
        RemovePropA(hwnd, "ReEndoOrigDlgProc");
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
        return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
    }
    if (msg == WM_TIMER && wParam == kTimerChooseColorHex) {
        syncChooseColorHexFromRgb(hwnd, false);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wParam) == kIdChooseColorHexEdit && HIWORD(wParam) == EN_CHANGE) {
        if (!GetPropA(hwnd, "ReEndoHexSync")) {
            char buf[32] = {};
            GetDlgItemTextA(hwnd, kIdChooseColorHexEdit, buf, static_cast<int>(sizeof(buf)));
            int r = 0, g = 0, b = 0;
            if (parseHexColorText(buf, r, g, b)) {
                DWORD packed = (1u << 24) | (static_cast<DWORD>(r) << 16) |
                               (static_cast<DWORD>(g) << 8) | static_cast<DWORD>(b);
                SetPropA(hwnd, "ReEndoLastRgb", reinterpret_cast<HANDLE>(static_cast<uintptr_t>(packed)));
                SetPropA(hwnd, "ReEndoHexSync", reinterpret_cast<HANDLE>(1));
                SetDlgItemInt(hwnd, 0x02C2, static_cast<UINT>(r), FALSE);
                SetDlgItemInt(hwnd, 0x02C3, static_cast<UINT>(g), FALSE);
                SetDlgItemInt(hwnd, 0x02C4, static_cast<UINT>(b), FALSE);
                RemovePropA(hwnd, "ReEndoHexSync");
            }
        }
        return 0;
    }
    if (msg == WM_SHOWWINDOW && wParam == TRUE) {
        applyDarkTitleBar(hwnd);
        attachChooseColorHexControl(hwnd);
        EnumChildWindows(hwnd, themeChildControlsProc, 0);
    }
    if (msg == WM_ERASEBKGND) {
        RECT rc; GetClientRect(hwnd, &rc);
        FillRect(reinterpret_cast<HDC>(wParam), &rc, g_dlgBrBg);
        return 1;
    }
    if (msg == WM_PAINT && GetDlgItem(hwnd, 0xFFFF) != nullptr &&
        GetDlgItem(hwnd, 0x02C6) == nullptr && GetDlgItem(hwnd, 0x02C8) == nullptr) {
        // Standard Win32 MessageBox paints a bright white footer strip in WM_PAINT;
        // paint clean #626675 across the whole dialog instead (icon/text/buttons are child controls).
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, g_dlgBrBg);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_CTLCOLORDLG || msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN) {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkMode(hdc, TRANSPARENT);
        SetBkColor(hdc, kColBg);
        SetTextColor(hdc, kColText);
        return reinterpret_cast<LRESULT>(g_dlgBrBg);
    }
    if (msg == WM_CTLCOLOREDIT) {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkColor(hdc, kColEditBg);
        SetTextColor(hdc, kColText);
        return reinterpret_cast<LRESULT>(g_dlgBrEdit);
    }
    if (msg == WM_CTLCOLORLISTBOX) {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkColor(hdc, kColListBg);
        SetTextColor(hdc, kColText);
        return reinterpret_cast<LRESULT>(g_dlgBrList);
    }
    return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK dlgCbtHookProc(int code, WPARAM wParam, LPARAM lParam) {
    // Top-level #32770 dialogs are inspected on HCBT_ACTIVATE (once title & children exist);
    // child #32770 property pages (e.g. Display Options tabs) never receive HCBT_ACTIVATE,
    // so subclass WS_CHILD #32770 dialogs on HCBT_CREATEWND!
    if (code == HCBT_ACTIVATE || code == HCBT_CREATEWND) {
        HWND hwnd = reinterpret_cast<HWND>(wParam);
        if (hwnd && IsWindow(hwnd) && !GetPropA(hwnd, "ReEndoOrigDlgProc")) {
            bool isChild = (GetWindowLongA(hwnd, GWL_STYLE) & WS_CHILD) != 0;
            if (code == HCBT_CREATEWND && !isChild) {
                return CallNextHookEx(nullptr, code, wParam, lParam);
            }
            char cls[32] = {};
            if (GetClassNameA(hwnd, cls, static_cast<int>(sizeof(cls))) > 0 && strcmp(cls, "#32770") == 0) {
                // Skip Explorer Open/Save file dialogs (0x0470); ChooseColor IS themed safely
                // because WM_PAINT skips ChooseColor (0x02C6/0x02C8) so all colour swatches & spectrum render!
                bool isComDlgFile = (!isChild && GetDlgItem(hwnd, 0x0470) != nullptr);
                if (!isComDlgFile) {
                    if (!g_dlgBrBg)   g_dlgBrBg   = CreateSolidBrush(kColBg);
                    if (!g_dlgBrEdit) g_dlgBrEdit = CreateSolidBrush(kColEditBg);
                    if (!g_dlgBrList) g_dlgBrList = CreateSolidBrush(kColListBg);
                    WNDPROC prev = reinterpret_cast<WNDPROC>(
                        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&themedStdDlgSubclassProc)));
                    if (prev) {
                        SetPropA(hwnd, "ReEndoOrigDlgProc", reinterpret_cast<HANDLE>(prev));
                        if (!isChild) {
                            applyDarkTitleBar(hwnd);
                            attachChooseColorHexControl(hwnd);
                        }
                        EnumChildWindows(hwnd, themeChildControlsProc, 0);
                        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
                    }
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

static void installStdDialogThemer() {
    if (!g_dlgCbtHook) {
        g_dlgCbtHook = SetWindowsHookExA(WH_CBT, dlgCbtHookProc, nullptr, GetCurrentThreadId());
    }
}

static void installStdDialogThemerForCurrentThread() {
    static thread_local HHOOK tl_cbtHook = nullptr;
    if (!tl_cbtHook) {
        tl_cbtHook = SetWindowsHookExA(WH_CBT, dlgCbtHookProc, nullptr, GetCurrentThreadId());
    }
}

// ============================================================================
// Dark Title Bar + Dark Menu Bar (WM_UAHDRAWMENU / WM_UAHDRAWMENUITEM) + Dark Popup Menus
// ============================================================================
struct ReEndoUahMenu {
    HMENU hmenu;
    HDC   hdc;
    DWORD dwFlags;
};
struct ReEndoUahMenuItemMetrics {
    DWORD rgsizeBar[2];
    DWORD rgsizePopup[4];
};
struct ReEndoUahMenuPopupMetrics {
    DWORD rgcx[4];
    DWORD fUpdateMaxWidths;
};
struct ReEndoUahMenuItem {
    int iPosition;
    ReEndoUahMenuItemMetrics umim;
    ReEndoUahMenuPopupMetrics umpm;
};
struct ReEndoUahDrawMenuItem {
    DRAWITEMSTRUCT dis;
    ReEndoUahMenu  um;
    ReEndoUahMenuItem umi;
};

static constexpr COLORREF kColMenuBarBg   = kColBg;            // #626675 — matches gizmo toolbar seamlessly
static constexpr COLORREF kColMainTitleBg = RGB(82, 86, 100);  // #525664 — subtle dark slate step above #626675

static HFONT getMenuBarFont() {
    static HFONT s_font = nullptr;
    if (!s_font) {
        NONCLIENTMETRICSA ncm = {};
        ncm.cbSize = sizeof(ncm);
        if (SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
            s_font = CreateFontIndirectA(&ncm.lfMenuFont);
        }
    }
    return s_font;
}

static void paintMenuBarBottomLine(HWND hwnd) {
    MENUBARINFO mbi = {};
    mbi.cbSize = sizeof(mbi);
    if (!GetMenuBarInfo(hwnd, OBJID_MENU, 0, &mbi)) return;
    RECT winRc = {};
    GetWindowRect(hwnd, &winRc);
    RECT lineRc = mbi.rcBar;
    OffsetRect(&lineRc, -winRc.left, -winRc.top);
    lineRc.top = lineRc.bottom;
    lineRc.bottom = lineRc.top + 2;
    HDC hdc = GetWindowDC(hwnd);
    if (hdc) {
        HBRUSH br = CreateSolidBrush(kColMenuBarBg);
        FillRect(hdc, &lineRc, br);
        DeleteObject(br);
        ReleaseDC(hwnd, hdc);
    }
}

static LRESULT CALLBACK themedTopDockSeamProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC orig = reinterpret_cast<WNDPROC>(GetPropA(hwnd, "ReEndoOrigDockSeamProc"));
    if (!orig) return DefWindowProcA(hwnd, msg, wParam, lParam);

    if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "ReEndoOrigDockSeamProc");
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
        return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
    }
    if (msg == WM_NCPAINT || msg == WM_PAINT) {
        LRESULT r = CallWindowProcA(orig, hwnd, msg, wParam, lParam);
        RECT rc = {};
        GetWindowRect(hwnd, &rc);
        int w = rc.right - rc.left;
        if (w > 0) {
            HDC hdc = GetWindowDC(hwnd);
            if (hdc) {
                RECT topStrip = { 0, 0, w, 3 };
                HBRUSH br = CreateSolidBrush(kColMenuBarBg);
                FillRect(hdc, &topStrip, br);
                DeleteObject(br);
                ReleaseDC(hwnd, hdc);
            }
        }
        return r;
    }
    return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
}

static BOOL CALLBACK attachTopDockSeamProc(HWND child, LPARAM lp) {
    HWND mainHwnd = reinterpret_cast<HWND>(lp);
    if (!child || !IsWindow(child) || !IsWindowVisible(child)) return TRUE;
    RECT rc = {};
    GetWindowRect(child, &rc);
    POINT pt = { rc.left, rc.top };
    ScreenToClient(mainHwnd, &pt);
    int h = rc.bottom - rc.top;
    // Only touch top dockbar / toolbar strips sitting right under the menu bar (y in [-2..4], h in [16..64])
    if (pt.y >= -2 && pt.y <= 4 && h >= 16 && h <= 64) {
        char cls[64] = {};
        GetClassNameA(child, cls, static_cast<int>(sizeof(cls)));
        if (_stricmp(cls, "ToolbarWindow32") == 0 || strstr(cls, "AfxControlBar") != nullptr) {
            if (!GetPropA(child, "ReEndoOrigDockSeamProc")) {
                WNDPROC prev = reinterpret_cast<WNDPROC>(
                    SetWindowLongPtrA(child, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&themedTopDockSeamProc)));
                if (prev) {
                    SetPropA(child, "ReEndoOrigDockSeamProc", reinterpret_cast<HANDLE>(prev));
                    RedrawWindow(child, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
                }
            }
        }
    }
    return TRUE;
}

static LRESULT CALLBACK themedMainFrameMenuProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC orig = reinterpret_cast<WNDPROC>(GetPropA(hwnd, "ReEndoOrigMenuBarProc"));
    if (!orig) return DefWindowProcA(hwnd, msg, wParam, lParam);

    if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "ReEndoOrigMenuBarProc");
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
        return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
    }
    if (msg == 0x0091 /*WM_UAHDRAWMENU*/) {
        auto* pUDM = reinterpret_cast<ReEndoUahMenu*>(lParam);
        if (pUDM && pUDM->hdc) {
            MENUBARINFO mbi = {};
            mbi.cbSize = sizeof(mbi);
            if (GetMenuBarInfo(hwnd, OBJID_MENU, 0, &mbi)) {
                RECT winRc = {};
                GetWindowRect(hwnd, &winRc);
                RECT rc = mbi.rcBar;
                OffsetRect(&rc, -winRc.left, -winRc.top);
                HBRUSH br = CreateSolidBrush(kColMenuBarBg);
                FillRect(pUDM->hdc, &rc, br);
                DeleteObject(br);
                return TRUE;
            }
        }
    }
    if (msg == 0x0092 /*WM_UAHDRAWMENUITEM*/) {
        auto* pUDMI = reinterpret_cast<ReEndoUahDrawMenuItem*>(lParam);
        if (pUDMI && pUDMI->um.hdc && pUDMI->um.hmenu) {
            char label[128] = {};
            GetMenuStringA(pUDMI->um.hmenu, static_cast<UINT>(pUDMI->umi.iPosition),
                           label, static_cast<int>(sizeof(label)), MF_BYPOSITION);

            UINT st = pUDMI->dis.itemState;
            bool isSel = (st & ODS_SELECTED) != 0;
            bool isHot = (st & 0x0040 /*ODS_HOTLIGHT*/) != 0;
            bool isDis = (st & (ODS_DISABLED | ODS_GRAYED)) != 0;

            COLORREF bgCol = isSel ? kColAccent : (isHot ? kColBtnHot : kColMenuBarBg);
            HBRUSH br = CreateSolidBrush(bgCol);
            FillRect(pUDMI->um.hdc, &pUDMI->dis.rcItem, br);
            DeleteObject(br);

            HFONT hf = getMenuBarFont();
            HGDIOBJ oldF = hf ? SelectObject(pUDMI->um.hdc, hf) : nullptr;
            SetBkMode(pUDMI->um.hdc, TRANSPARENT);
            SetTextColor(pUDMI->um.hdc, isDis ? kColTextMuted : kColText);
            UINT dtFlags = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
            if (st & 0x0100 /*ODS_NOACCEL*/) dtFlags |= DT_HIDEPREFIX;
            DrawTextA(pUDMI->um.hdc, label, -1, &pUDMI->dis.rcItem, dtFlags);
            if (oldF) SelectObject(pUDMI->um.hdc, oldF);
            return TRUE;
        }
    }
    if (msg == WM_NCPAINT || msg == WM_NCACTIVATE) {
        LRESULT r = CallWindowProcA(orig, hwnd, msg, wParam, lParam);
        paintMenuBarBottomLine(hwnd);
        return r;
    }
    return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
}

static void enableDarkPopupMenusOnce() {
    static bool done = false;
    if (done) return;
    done = true;
    HMODULE hUx = LoadLibraryA("uxtheme.dll");
    if (!hUx) return;
    typedef int (WINAPI *FnSetPreferredAppMode)(int);
    typedef void (WINAPI *FnFlushMenuThemes)(void);
    auto fnSetMode = reinterpret_cast<FnSetPreferredAppMode>(GetProcAddress(hUx, MAKEINTRESOURCEA(135)));
    auto fnFlush   = reinterpret_cast<FnFlushMenuThemes>(GetProcAddress(hUx, MAKEINTRESOURCEA(136)));
    if (fnSetMode) fnSetMode(2 /*ForceDark*/);
    if (fnFlush)   fnFlush();
}

static void themeMainWindowFrame(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    enableDarkPopupMenusOnce();
    applyDarkTitleBar(hwnd);
    // Use lighter slate #525664 on the main frame caption so it flows cleanly into the #626675 menu & toolbar
    {
        HMODULE hDwm = GetModuleHandleA("dwmapi.dll");
        if (hDwm) {
            auto pfnDwm = reinterpret_cast<FnDwmSetWindowAttribute>(GetProcAddress(hDwm, "DwmSetWindowAttribute"));
            if (pfnDwm) {
                COLORREF cap = kColMainTitleBg;
                pfnDwm(hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &cap, sizeof(cap));
            }
        }
    }
    if (!GetPropA(hwnd, "ReEndoOrigMenuBarProc")) {
        WNDPROC prev = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&themedMainFrameMenuProc)));
        if (prev) {
            SetPropA(hwnd, "ReEndoOrigMenuBarProc", reinterpret_cast<HANDLE>(prev));
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            DrawMenuBar(hwnd);
        }
    }
    EnumChildWindows(hwnd, attachTopDockSeamProc, reinterpret_cast<LPARAM>(hwnd));
}

} // namespace EndorphinFileDialog
