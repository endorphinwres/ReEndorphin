#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace EndorphinMergeChar {

// ============================================================================
// Pure Testable XML Merge Core (no Endorphin runtime dependency)
// ============================================================================
struct XmlSpan {
    size_t openStart  = std::string::npos; // '<' of opening tag
    size_t openEnd    = std::string::npos; // index right after '>' of opening tag
    size_t closeStart = std::string::npos; // '<' of closing tag (or openEnd if self-closing)
    size_t closeEnd   = std::string::npos; // index right after '>' of closing tag
    bool   selfClose  = false;
    bool   valid() const { return openStart != std::string::npos && closeEnd != std::string::npos; }
};

// Find matching top-level or nested tag `<tagName ...>...</tagName>` (handles nesting of same tagName)
static inline XmlSpan findXmlElement(const std::string& xml, const char* tagName, size_t searchFrom = 0) {
    XmlSpan res;
    if (!tagName || !tagName[0]) return res;
    std::string openPat = std::string("<") + tagName;
    std::string closePat = std::string("</") + tagName + ">";
    const size_t openLen = openPat.size();
    const size_t closeLen = closePat.size();
    const size_t n = xml.size();

    size_t pos = searchFrom;
    while (pos < n) {
        size_t found = xml.find(openPat, pos);
        if (found == std::string::npos) return res;
        size_t after = found + openLen;
        if (after < n) {
            char ch = xml[after];
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '>' && ch != '/') {
                pos = after;
                continue;
            }
        }
        // Find end of opening tag (respecting quotes)
        bool inQ = false;
        size_t gt = std::string::npos;
        for (size_t i = after; i < n; ++i) {
            if (xml[i] == '"') inQ = !inQ;
            else if (!inQ && xml[i] == '>') { gt = i; break; }
        }
        if (gt == std::string::npos) return res;

        res.openStart = found;
        res.openEnd   = gt + 1;
        if (gt > found && xml[gt - 1] == '/') {
            res.selfClose  = true;
            res.closeStart = gt + 1;
            res.closeEnd   = gt + 1;
            return res;
        }

        // Track nesting depth of <tagName ...> vs </tagName>
        int depth = 1;
        size_t cur = gt + 1;
        while (cur < n && depth > 0) {
            size_t nextOpen  = xml.find(openPat, cur);
            size_t nextClose = xml.find(closePat, cur);
            if (nextClose == std::string::npos) {
                res.openStart = std::string::npos;
                return res;
            }
            if (nextOpen != std::string::npos && nextOpen < nextClose) {
                size_t a2 = nextOpen + openLen;
                bool validOpen = (a2 < n && (xml[a2] == ' ' || xml[a2] == '\t' || xml[a2] == '\r' ||
                                             xml[a2] == '\n' || xml[a2] == '>' || xml[a2] == '/'));
                if (validOpen) {
                    bool q2 = false;
                    size_t gt2 = std::string::npos;
                    for (size_t i = a2; i < n; ++i) {
                        if (xml[i] == '"') q2 = !q2;
                        else if (!q2 && xml[i] == '>') { gt2 = i; break; }
                    }
                    if (gt2 == std::string::npos) { res.openStart = std::string::npos; return res; }
                    if (xml[gt2 - 1] != '/') depth++;
                    cur = gt2 + 1;
                } else {
                    cur = a2;
                }
            } else {
                depth--;
                if (depth == 0) {
                    res.closeStart = nextClose;
                    res.closeEnd   = nextClose + closeLen;
                    return res;
                }
                cur = nextClose + closeLen;
            }
        }
        res.openStart = std::string::npos;
        return res;
    }
    return res;
}

static inline std::string getXmlAttr(const std::string& tagHeader, const char* attrName) {
    std::string pat = std::string(" ") + attrName + "=\"";
    size_t p = tagHeader.find(pat);
    if (p == std::string::npos) {
        pat = std::string("\t") + attrName + "=\"";
        p = tagHeader.find(pat);
    }
    if (p == std::string::npos) return "";
    size_t vStart = p + pat.size();
    size_t vEnd   = tagHeader.find('"', vStart);
    if (vEnd == std::string::npos) return "";
    return tagHeader.substr(vStart, vEnd - vStart);
}

static inline std::string setOrReplaceXmlAttr(const std::string& tagHeader, const char* attrName, const std::string& newVal) {
    std::string pat = std::string(" ") + attrName + "=\"";
    size_t p = tagHeader.find(pat);
    if (p != std::string::npos) {
        size_t vStart = p + pat.size();
        size_t vEnd   = tagHeader.find('"', vStart);
        if (vEnd != std::string::npos) {
            return tagHeader.substr(0, vStart) + newVal + tagHeader.substr(vEnd);
        }
    }
    size_t insertPos = tagHeader.rfind('>');
    if (insertPos != std::string::npos) {
        if (insertPos > 0 && tagHeader[insertPos - 1] == '/') --insertPos;
        return tagHeader.substr(0, insertPos) + " " + attrName + "=\"" + newVal + "\"" + tagHeader.substr(insertPos);
    }
    return tagHeader;
}

// Strip the Environment's invisible GroundCollision surface so loading the merged character
// into another scene never creates a duplicate ground plane!
static inline std::string stripGroundCollisionFromEnvXml(const std::string& envXml, int* outRemovedCount = nullptr) {
    std::string out;
    out.reserve(envXml.size());
    size_t cur = 0;
    int removed = 0;
    while (cur < envXml.size()) {
        XmlSpan sp = findXmlElement(envXml, "CollisionSurface", cur);
        if (!sp.valid()) {
            out.append(envXml, cur, envXml.size() - cur);
            break;
        }
        std::string elem = envXml.substr(sp.openStart, sp.closeEnd - sp.openStart);
        std::string openTag = envXml.substr(sp.openStart, sp.openEnd - sp.openStart);
        std::string disp = getXmlAttr(openTag, "displayName");
        std::string name = getXmlAttr(openTag, "name");
        bool isGround = (disp == "GroundCollision") ||
                        (name == "background01") ||
                        (elem.find("renderMaterial=\"background\"") != std::string::npos);
        if (isGround) {
            out.append(envXml, cur, sp.openStart - cur);
            removed++;
        } else {
            out.append(envXml, cur, sp.closeEnd - cur);
        }
        cur = sp.closeEnd;
    }
    if (outRemovedCount) *outRemovedCount = removed;
    return out;
}

// Prefix all internal node names and cross-references inside a character/environment XML fragment
// so multiple characters + environment can coexist in one <Character> with zero name collisions.
static inline std::string prefixXmlFragmentNames(const std::string& fragment, const std::string& prefix) {
    if (fragment.empty() || prefix.empty()) return fragment;

    static const char* kRefAttrs[] = {
        "name", "metaBody", "metaBody0", "metaBody1",
        "body0", "body1", "marker", "marker0", "marker1",
        "joint", "joint0", "joint1", "parent", "target", "source", "node", "child"
    };
    static constexpr size_t kRefAttrCount = sizeof(kRefAttrs) / sizeof(kRefAttrs[0]);

    std::string out;
    out.reserve(fragment.size() + fragment.size() / 8);
    const size_t n = fragment.size();
    size_t i = 0;

    while (i < n) {
        size_t lt = fragment.find('<', i);
        if (lt == std::string::npos) {
            out.append(fragment, i, n - i);
            break;
        }
        out.append(fragment, i, lt - i);

        // Find end of this tag
        bool inQ = false;
        size_t gt = std::string::npos;
        for (size_t j = lt + 1; j < n; ++j) {
            if (fragment[j] == '"') inQ = !inQ;
            else if (!inQ && fragment[j] == '>') { gt = j; break; }
        }
        if (gt == std::string::npos) {
            out.append(fragment, lt, n - lt);
            break;
        }

        std::string tag = fragment.substr(lt, gt - lt + 1);
        // Skip closing tags, comments, processing instructions, and TransformMatrix/Geometry/preRotation/postRotation
        bool isClosing = (tag.size() > 1 && (tag[1] == '/' || tag[1] == '!' || tag[1] == '?'));
        if (!isClosing) {
            // Extract tag name
            size_t tEnd = 1;
            while (tEnd < tag.size() && tag[tEnd] != ' ' && tag[tEnd] != '\t' &&
                   tag[tEnd] != '\r' && tag[tEnd] != '\n' && tag[tEnd] != '>' && tag[tEnd] != '/') {
                ++tEnd;
            }
            std::string tName = tag.substr(1, tEnd - 1);
            // Don't prefix attributes on pure math/geometry tags
            bool skipTag = (tName == "Geometry" || tName == "TransformMatrix" ||
                            tName == "Vi" || tName == "Vj" || tName == "Vk" || tName == "Vp" ||
                            tName == "preRotation" || tName == "postRotation" ||
                            tName == "Mesh" || tName == "Vertex" || tName == "Face" ||
                            tName == "Normal" || tName == "TexCoord");
            if (!skipTag) {
                for (size_t a = 0; a < kRefAttrCount; ++a) {
                    std::string pat = std::string(" ") + kRefAttrs[a] + "=\"";
                    size_t pos = 0;
                    while ((pos = tag.find(pat, pos)) != std::string::npos) {
                        size_t vStart = pos + pat.size();
                        size_t vEnd   = tag.find('"', vStart);
                        if (vEnd == std::string::npos) break;
                        std::string val = tag.substr(vStart, vEnd - vStart);
                        // Never prefix Endorphin's built-in reserved sentinel "WORLD"
                        bool isReserved = (val == "WORLD" || val == "world");
                        if (!val.empty() && !isReserved && val.compare(0, prefix.size(), prefix) != 0) {
                            tag.replace(vStart, val.size(), prefix + val);
                            pos = vStart + prefix.size() + val.size() + 1;
                        } else {
                            pos = vEnd + 1;
                        }
                    }
                }
            }
        }
        out.append(tag);
        i = gt + 1;
    }
    return out;
}

struct MergeSourceDoc {
    std::string xml;
    std::string prefix;
    bool        isEnvironment = false;
};

struct MergeResult {
    bool        ok = false;
    std::string mergedXml;
    int         charsMerged = 0;
    bool        envIncluded = false;
    int         groundSurfacesStripped = 0;
    int         charTransformsBaked = 0;
    int         massObjectsFrozen = 0;
};

struct XmlMat4 {
    float vi[3] = { 1.0f, 0.0f, 0.0f };
    float vj[3] = { 0.0f, 1.0f, 0.0f };
    float vk[3] = { 0.0f, 0.0f, 1.0f };
    float vp[3] = { 0.0f, 0.0f, 0.0f };
};

static inline float parseXmlFloatAttr(const std::string& tag, const char* hexAttr, const char* decAttr, float fallback) {
    std::string hx = getXmlAttr(tag, hexAttr);
    if (hx.size() == 8) {
        char* endp = nullptr;
        unsigned long bits = strtoul(hx.c_str(), &endp, 16);
        if (endp && *endp == '\0') {
            uint32_t u = static_cast<uint32_t>(bits);
            float f = fallback;
            memcpy(&f, &u, sizeof(float));
            if (f == f) return f; // finite / non-NaN
        }
    }
    std::string dec = getXmlAttr(tag, decAttr);
    if (!dec.empty()) {
        char* endp = nullptr;
        float f = strtof(dec.c_str(), &endp);
        if (endp && endp != dec.c_str() && f == f) return f;
    }
    return fallback;
}

static inline bool parseXmlVec3(const std::string& tmXml, const char* vecTag, float out[3]) {
    XmlSpan sp = findXmlElement(tmXml, vecTag);
    if (!sp.valid()) return false;
    std::string hdr = tmXml.substr(sp.openStart, sp.openEnd - sp.openStart);
    out[0] = parseXmlFloatAttr(hdr, "bx", "x", out[0]);
    out[1] = parseXmlFloatAttr(hdr, "by", "y", out[1]);
    out[2] = parseXmlFloatAttr(hdr, "bz", "z", out[2]);
    return true;
}

static inline bool parseTransformMatrixXml(const std::string& tmXml, XmlMat4& out) {
    XmlMat4 m;
    bool ok = parseXmlVec3(tmXml, "Vi", m.vi) &&
              parseXmlVec3(tmXml, "Vj", m.vj) &&
              parseXmlVec3(tmXml, "Vk", m.vk) &&
              parseXmlVec3(tmXml, "Vp", m.vp);
    if (ok) out = m;
    return ok;
}

static inline XmlMat4 mulXmlMat4(const XmlMat4& a, const XmlMat4& b) {
    XmlMat4 c;
    auto xformVec = [&](const float v[3], float dst[3]) {
        dst[0] = a.vi[0] * v[0] + a.vj[0] * v[1] + a.vk[0] * v[2];
        dst[1] = a.vi[1] * v[0] + a.vj[1] * v[1] + a.vk[1] * v[2];
        dst[2] = a.vi[2] * v[0] + a.vj[2] * v[1] + a.vk[2] * v[2];
    };
    xformVec(b.vi, c.vi);
    xformVec(b.vj, c.vj);
    xformVec(b.vk, c.vk);
    xformVec(b.vp, c.vp);
    c.vp[0] += a.vp[0];
    c.vp[1] += a.vp[1];
    c.vp[2] += a.vp[2];
    return c;
}

static inline bool isIdentityXmlMat4(const XmlMat4& m) {
    auto nearEq = [](float a, float b) { float d = a - b; return d > -1e-6f && d < 1e-6f; };
    return nearEq(m.vi[0], 1.0f) && nearEq(m.vi[1], 0.0f) && nearEq(m.vi[2], 0.0f) &&
           nearEq(m.vj[0], 0.0f) && nearEq(m.vj[1], 1.0f) && nearEq(m.vj[2], 0.0f) &&
           nearEq(m.vk[0], 0.0f) && nearEq(m.vk[1], 0.0f) && nearEq(m.vk[2], 1.0f) &&
           nearEq(m.vp[0], 0.0f) && nearEq(m.vp[1], 0.0f) && nearEq(m.vp[2], 0.0f);
}

static inline XmlMat4 invertXmlMat4(const XmlMat4& m) {
    // Columns are vi, vj, vk; row r, col c: a[r][c]
    const float a00 = m.vi[0], a01 = m.vj[0], a02 = m.vk[0];
    const float a10 = m.vi[1], a11 = m.vj[1], a12 = m.vk[1];
    const float a20 = m.vi[2], a21 = m.vj[2], a22 = m.vk[2];

    const float c00 =  (a11 * a22 - a12 * a21);
    const float c01 = -(a10 * a22 - a12 * a20);
    const float c02 =  (a10 * a21 - a11 * a20);

    const float c10 = -(a01 * a22 - a02 * a21);
    const float c11 =  (a00 * a22 - a02 * a20);
    const float c12 = -(a00 * a21 - a01 * a20);

    const float c20 =  (a01 * a12 - a02 * a11);
    const float c21 = -(a00 * a12 - a02 * a10);
    const float c22 =  (a00 * a11 - a01 * a10);

    const float det = a00 * c00 + a01 * c01 + a02 * c02;
    if (det > -1e-12f && det < 1e-12f) return XmlMat4{};
    const float invDet = 1.0f / det;

    // Adj(A) = C^T, so inv(A) column 0 = [c00, c01, c02]*invDet, etc.
    XmlMat4 inv;
    inv.vi[0] = c00 * invDet; inv.vj[0] = c10 * invDet; inv.vk[0] = c20 * invDet;
    inv.vi[1] = c01 * invDet; inv.vj[1] = c11 * invDet; inv.vk[1] = c21 * invDet;
    inv.vi[2] = c02 * invDet; inv.vj[2] = c12 * invDet; inv.vk[2] = c22 * invDet;

    inv.vp[0] = -(inv.vi[0] * m.vp[0] + inv.vj[0] * m.vp[1] + inv.vk[0] * m.vp[2]);
    inv.vp[1] = -(inv.vi[1] * m.vp[0] + inv.vj[1] * m.vp[1] + inv.vk[1] * m.vp[2]);
    inv.vp[2] = -(inv.vi[2] * m.vp[0] + inv.vj[2] * m.vp[1] + inv.vk[2] * m.vp[2]);
    return inv;
}

static inline std::string formatXmlVec3Tag(const char* name, const float v[3], const char* indent) {
    uint32_t bx = 0, by = 0, bz = 0;
    memcpy(&bx, &v[0], 4);
    memcpy(&by, &v[1], 4);
    memcpy(&bz, &v[2], 4);
    char buf[256];
    snprintf(buf, sizeof(buf),
             "%s<%s bx=\"%08x\" x=\"%.6g\" by=\"%08x\" y=\"%.6g\" bz=\"%08x\" z=\"%.6g\"/>\n",
             indent, name, bx, v[0], by, v[1], bz, v[2]);
    return buf;
}

static inline std::string formatTransformMatrixXml(const XmlMat4& m, const char* indent) {
    std::string innerIndent = std::string(indent) + "\t";
    std::string out;
    out += indent;
    out += "<TransformMatrix>\n";
    out += formatXmlVec3Tag("Vi", m.vi, innerIndent.c_str());
    out += formatXmlVec3Tag("Vj", m.vj, innerIndent.c_str());
    out += formatXmlVec3Tag("Vk", m.vk, innerIndent.c_str());
    out += formatXmlVec3Tag("Vp", m.vp, innerIndent.c_str());
    out += indent;
    out += "</TransformMatrix>";
    return out;
}

static inline std::string removeXmlAttr(const std::string& tagHeader, const char* attrName) {
    std::string pat = std::string(" ") + attrName + "=\"";
    size_t p = tagHeader.find(pat);
    if (p == std::string::npos) return tagHeader;
    size_t vStart = p + pat.size();
    size_t vEnd   = tagHeader.find('"', vStart);
    if (vEnd == std::string::npos) return tagHeader;
    return tagHeader.substr(0, p) + tagHeader.substr(vEnd + 1);
}

// Find a DIRECT child element `<tagName ...>...</tagName>` inside a parent element's inner range
// [parentInnerStart, parentInnerEnd). Never matches deeply nested tags like <Characterization><ChildNodes>!
static inline XmlSpan findDirectChildElement(const std::string& xml, size_t innerStart, size_t innerEnd, const char* tagName) {
    XmlSpan res;
    if (!tagName || !tagName[0] || innerStart >= innerEnd || innerEnd > xml.size()) return res;
    size_t pos = innerStart;
    int depth = 0;
    while (pos < innerEnd) {
        size_t lt = xml.find('<', pos);
        if (lt == std::string::npos || lt >= innerEnd) break;
        if (lt + 1 >= innerEnd) break;
        char c1 = xml[lt + 1];
        if (c1 == '!' || c1 == '?') {
            size_t gt = xml.find('>', lt + 2);
            if (gt == std::string::npos || gt >= innerEnd) break;
            pos = gt + 1;
            continue;
        }
        bool inQ = false;
        size_t gt = std::string::npos;
        for (size_t i = lt + 1; i < innerEnd; ++i) {
            if (xml[i] == '"') inQ = !inQ;
            else if (!inQ && xml[i] == '>') { gt = i; break; }
        }
        if (gt == std::string::npos) break;

        if (c1 == '/') {
            if (depth > 0) --depth;
            pos = gt + 1;
            continue;
        }
        bool selfClose = (gt > lt && xml[gt - 1] == '/');
        if (depth == 0) {
            size_t nameEnd = lt + 1;
            while (nameEnd < gt && xml[nameEnd] != ' ' && xml[nameEnd] != '\t' &&
                   xml[nameEnd] != '\r' && xml[nameEnd] != '\n' && xml[nameEnd] != '/') {
                ++nameEnd;
            }
            if (xml.compare(lt + 1, nameEnd - (lt + 1), tagName) == 0) {
                return findXmlElement(xml, tagName, lt);
            }
        }
        if (!selfClose) ++depth;
        pos = gt + 1;
    }
    return res;
}

static inline std::string extractDirectChildInnerXml(const std::string& xml, const XmlSpan& rootSp, const char* tagName) {
    XmlSpan sp = findDirectChildElement(xml, rootSp.openEnd, rootSp.closeStart, tagName);
    if (!sp.valid() || sp.selfClose) return "";
    return xml.substr(sp.openEnd, sp.closeStart - sp.openEnd);
}

// Convert a secondary <Skeleton ...>...</Skeleton> into a <Null ...>...</Null> joint node
// so it can be cleanly mounted inside the primary <Skeleton>'s <ChildJoints>
static inline std::string convertSkeletonToChildNull(const std::string& skelXml) {
    XmlSpan sp = findXmlElement(skelXml, "Skeleton");
    if (!sp.valid()) return "";
    std::string openTag = skelXml.substr(sp.openStart, sp.openEnd - sp.openStart);
    if (openTag.compare(0, 9, "<Skeleton") == 0) {
        openTag.replace(0, 9, "<Null");
    }
    openTag = removeXmlAttr(openTag, "dofOrder");
    if (sp.selfClose) {
        return openTag;
    }
    std::string inner = skelXml.substr(sp.openEnd, sp.closeStart - sp.openEnd);
    return openTag + inner + "</Null>";
}

// Compose a Character-level <TransformMatrix> (charTm) into a root <Skeleton> or <Null> joint XML.
// Replaces an existing direct child <TransformMatrix> with (charTm * skelTm), or inserts charTm if absent.
static inline std::string applyCharTransformToJointXml(const std::string& jointXml, const XmlMat4& charTm) {
    // Find opening tag end and closing tag start of the root joint element
    size_t lt = jointXml.find('<');
    if (lt == std::string::npos) return jointXml;
    size_t nameEnd = lt + 1;
    while (nameEnd < jointXml.size() && jointXml[nameEnd] != ' ' && jointXml[nameEnd] != '\t' &&
           jointXml[nameEnd] != '\r' && jointXml[nameEnd] != '\n' && jointXml[nameEnd] != '>' && jointXml[nameEnd] != '/') {
        ++nameEnd;
    }
    std::string rootTag = jointXml.substr(lt + 1, nameEnd - (lt + 1));
    XmlSpan rootSp = findXmlElement(jointXml, rootTag.c_str(), lt);
    if (!rootSp.valid() || rootSp.selfClose) return jointXml;

    XmlSpan tmSp = findDirectChildElement(jointXml, rootSp.openEnd, rootSp.closeStart, "TransformMatrix");
    if (tmSp.valid()) {
        XmlMat4 skelTm;
        std::string existingTm = jointXml.substr(tmSp.openStart, tmSp.closeEnd - tmSp.openStart);
        if (parseTransformMatrixXml(existingTm, skelTm)) {
            XmlMat4 combined = mulXmlMat4(charTm, skelTm);
            std::string repl = formatTransformMatrixXml(combined, "\t\t");
            return jointXml.substr(0, tmSp.openStart) + repl + jointXml.substr(tmSp.closeEnd);
        }
        return jointXml;
    } else {
        std::string ins = "\n" + formatTransformMatrixXml(charTm, "\t\t");
        return jointXml.substr(0, rootSp.openEnd) + ins + jointXml.substr(rootSp.openEnd);
    }
}

// Collect metaBody names referenced by `<tagName ... metaBody="...">` anywhere in xml
static inline void collectMetaBodiesForJointTag(const std::string& xml, const char* tagName,
                                                std::unordered_set<std::string>& outSet) {
    std::string openPat = std::string("<") + tagName;
    size_t pos = 0;
    const size_t n = xml.size();
    while (pos < n) {
        size_t found = xml.find(openPat, pos);
        if (found == std::string::npos) break;
        size_t after = found + openPat.size();
        if (after < n && (xml[after] == ' ' || xml[after] == '\t' || xml[after] == '\r' ||
                          xml[after] == '\n' || xml[after] == '>' || xml[after] == '/')) {
            bool inQ = false;
            size_t gt = std::string::npos;
            for (size_t i = after; i < n; ++i) {
                if (xml[i] == '"') inQ = !inQ;
                else if (!inQ && xml[i] == '>') { gt = i; break; }
            }
            if (gt == std::string::npos) break;
            std::string hdr = xml.substr(found, gt - found + 1);
            std::string mb = getXmlAttr(hdr, "metaBody");
            if (!mb.empty() && mb != "WORLD" && mb != "world") {
                outSet.insert(mb);
            }
            pos = gt + 1;
        } else {
            pos = after;
        }
    }
}

// Strip <InertialBody>...</InertialBody> from every <MetaBody name="M"> where M is in freezeSet,
// turning dynamic MassObjects into rock-solid static collision bodies (zero Constraints needed).
static inline std::string freezeMassObjectMetaBodies(const std::string& metaBodiesXml,
                                                     const std::unordered_set<std::string>& freezeSet,
                                                     int* outFrozenCount = nullptr) {
    if (freezeSet.empty()) {
        if (outFrozenCount) *outFrozenCount = 0;
        return metaBodiesXml;
    }
    std::string out;
    out.reserve(metaBodiesXml.size());
    size_t cur = 0;
    int frozen = 0;
    while (cur < metaBodiesXml.size()) {
        XmlSpan mbSp = findXmlElement(metaBodiesXml, "MetaBody", cur);
        if (!mbSp.valid()) {
            out.append(metaBodiesXml, cur, metaBodiesXml.size() - cur);
            break;
        }
        out.append(metaBodiesXml, cur, mbSp.openStart - cur);
        std::string mbOpen = metaBodiesXml.substr(mbSp.openStart, mbSp.openEnd - mbSp.openStart);
        std::string mbName = getXmlAttr(mbOpen, "name");
        std::string mbFull = metaBodiesXml.substr(mbSp.openStart, mbSp.closeEnd - mbSp.openStart);
        if (!mbName.empty() && freezeSet.count(mbName) > 0) {
            bool strippedAny = false;
            while (true) {
                XmlSpan ibSp = findXmlElement(mbFull, "InertialBody");
                if (!ibSp.valid()) break;
                mbFull.erase(ibSp.openStart, ibSp.closeEnd - ibSp.openStart);
                strippedAny = true;
            }
            if (strippedAny) frozen++;
        }
        out.append(mbFull);
        cur = mbSp.closeEnd;
    }
    if (outFrozenCount) *outFrozenCount = frozen;
    return out;
}

static inline MergeResult mergeCharacterXmlDocs(const std::vector<MergeSourceDoc>& docs,
                                                const std::string& mergedDisplayName,
                                                bool freezeMassObjects = false) {
    MergeResult res;
    if (docs.empty()) return res;

    // Pick primary doc: prefer first non-environment character; fall back to first doc
    size_t primaryIdx = 0;
    for (size_t i = 0; i < docs.size(); ++i) {
        if (!docs[i].isEnvironment) { primaryIdx = i; break; }
    }

    // Build root <Character ...> opening tag from primary
    XmlSpan primaryRootSp = findXmlElement(docs[primaryIdx].xml, "Character");
    if (!primaryRootSp.valid()) return res;
    std::string rootOpen = docs[primaryIdx].xml.substr(primaryRootSp.openStart, primaryRootSp.openEnd - primaryRootSp.openStart);
    rootOpen = setOrReplaceXmlAttr(rootOpen, "name", "MergedCharacter");
    rootOpen = setOrReplaceXmlAttr(rootOpen, "displayName", mergedDisplayName.empty() ? "MergedCharacter" : mergedDisplayName);
    // Always export as a regular loadable character (never environmentCharacter) and strip stale pathName
    rootOpen = setOrReplaceXmlAttr(rootOpen, "typeName", "simulationCharacter");
    rootOpen = setOrReplaceXmlAttr(rootOpen, "visible", "true");
    rootOpen = removeXmlAttr(rootOpen, "pathName");
    rootOpen = removeXmlAttr(rootOpen, "asfPath");

    // Compute primary root world transform (M_primaryChar * M_primarySkel) FIRST so every secondary
    // character spliced under primary <Skeleton><ChildJoints> is expressed in primary root's local frame:
    //   M_child_local = inv(M_primaryRoot) * M_secChar * M_secSkel
    XmlMat4 primaryRootMat;
    {
        XmlMat4 pCharTm, pSkelTm;
        XmlSpan pCharTmSp = findDirectChildElement(docs[primaryIdx].xml, primaryRootSp.openEnd, primaryRootSp.closeStart, "TransformMatrix");
        if (pCharTmSp.valid()) {
            parseTransformMatrixXml(docs[primaryIdx].xml.substr(pCharTmSp.openStart, pCharTmSp.closeEnd - pCharTmSp.openStart), pCharTm);
        }
        XmlSpan pSkelSp = findDirectChildElement(docs[primaryIdx].xml, primaryRootSp.openEnd, primaryRootSp.closeStart, "Skeleton");
        if (pSkelSp.valid() && !pSkelSp.selfClose) {
            XmlSpan pSkelTmSp = findDirectChildElement(docs[primaryIdx].xml, pSkelSp.openEnd, pSkelSp.closeStart, "TransformMatrix");
            if (pSkelTmSp.valid()) {
                parseTransformMatrixXml(docs[primaryIdx].xml.substr(pSkelTmSp.openStart, pSkelTmSp.closeEnd - pSkelTmSp.openStart), pSkelTm);
            }
        }
        primaryRootMat = mulXmlMat4(pCharTm, pSkelTm);
    }
    const XmlMat4 invPrimaryRootMat = invertXmlMat4(primaryRootMat);

    std::string allMarkers;
    std::string allMetaBodies;
    std::string allRelationships;
    std::string allChildNodes;
    std::string primarySkelXml;
    std::string extraSkelJoints;

    for (size_t i = 0; i < docs.size(); ++i) {
        const auto& d = docs[i];
        // Strip GroundCollision from EVERY source (handles both Environment and ring/stage characters built from Environment!)
        int stripped = 0;
        std::string workXml = stripGroundCollisionFromEnvXml(d.xml, &stripped);
        res.groundSurfacesStripped += stripped;
        if (d.isEnvironment) res.envIncluded = true;
        else res.charsMerged++;

        XmlSpan docRoot = findXmlElement(workXml, "Character");
        if (!docRoot.valid()) continue;

        const std::string& pfx = (i == primaryIdx) ? std::string("") : d.prefix;

        // Check if this <Character> has a direct <TransformMatrix> (scene position & rotation!)
        bool hasCharTm = false;
        XmlMat4 charTm;
        XmlSpan charTmSp = findDirectChildElement(workXml, docRoot.openEnd, docRoot.closeStart, "TransformMatrix");
        if (charTmSp.valid()) {
            std::string tmStr = workXml.substr(charTmSp.openStart, charTmSp.closeEnd - charTmSp.openStart);
            if (parseTransformMatrixXml(tmStr, charTm)) {
                hasCharTm = true;
                res.charTransformsBaked++;
            }
        }

        std::string markers = extractDirectChildInnerXml(workXml, docRoot, "Markers");
        if (!markers.empty()) {
            allMarkers += prefixXmlFragmentNames(markers, pfx);
            allMarkers += "\n";
        }

        std::string metaBodies = extractDirectChildInnerXml(workXml, docRoot, "MetaBodies");
        if (!metaBodies.empty()) {
            allMetaBodies += prefixXmlFragmentNames(metaBodies, pfx);
            allMetaBodies += "\n";
        }

        std::string rels = extractDirectChildInnerXml(workXml, docRoot, "Relationships");
        if (!rels.empty()) {
            allRelationships += prefixXmlFragmentNames(rels, pfx);
            allRelationships += "\n";
        }

        std::string childNodes = extractDirectChildInnerXml(workXml, docRoot, "ChildNodes");
        if (!childNodes.empty()) {
            // Strip <Characterization> from secondary docs (Endorphin only allows one Characterization per Character)
            if (i != primaryIdx) {
                while (true) {
                    XmlSpan chSp = findXmlElement(childNodes, "Characterization");
                    if (!chSp.valid()) break;
                    childNodes.erase(chSp.openStart, chSp.closeEnd - chSp.openStart);
                }
            }
            // Only append if non-whitespace content remains (e.g. <Graphic> 3D models)
            if (childNodes.find('<') != std::string::npos) {
                allChildNodes += prefixXmlFragmentNames(childNodes, pfx);
                allChildNodes += "\n";
            }
        }

        XmlSpan skSp = findDirectChildElement(workXml, docRoot.openEnd, docRoot.closeStart, "Skeleton");
        if (skSp.valid()) {
            std::string skelFull = workXml.substr(skSp.openStart, skSp.closeEnd - skSp.openStart);
            if (i == primaryIdx) {
                primarySkelXml = hasCharTm ? applyCharTransformToJointXml(skelFull, charTm) : skelFull;
            } else {
                std::string prefixed = prefixXmlFragmentNames(skelFull, pfx);
                std::string asNull = convertSkeletonToChildNull(prefixed);
                XmlMat4 relCharTm = mulXmlMat4(invPrimaryRootMat, charTm);
                if (!isIdentityXmlMat4(relCharTm)) {
                    asNull = applyCharTransformToJointXml(asNull, relCharTm);
                }
                extraSkelJoints += "\t\t\t" + asNull + "\n";
            }
        }
    }

    // Splice extraSkelJoints into primarySkelXml's <ChildJoints>
    if (!primarySkelXml.empty() && !extraSkelJoints.empty()) {
        XmlSpan cjSp = findXmlElement(primarySkelXml, "ChildJoints");
        if (cjSp.valid() && !cjSp.selfClose) {
            primarySkelXml.insert(cjSp.closeStart, "\n" + extraSkelJoints + "\t\t");
        } else if (cjSp.valid() && cjSp.selfClose) {
            primarySkelXml.replace(cjSp.openStart, cjSp.closeEnd - cjSp.openStart,
                                   "<ChildJoints>\n" + extraSkelJoints + "\t\t</ChildJoints>");
        } else {
            size_t closeSk = primarySkelXml.rfind("</Skeleton>");
            if (closeSk != std::string::npos) {
                primarySkelXml.insert(closeSk, "\n\t\t<ChildJoints>\n" + extraSkelJoints + "\t\t</ChildJoints>\n\t");
            }
        }
    }

    // Optional: freeze dynamic MassObjects (Null-joint bodies) as static by stripping <InertialBody>,
    // while keeping SkeletalJoint bodies (like flexible ropes) dynamic.
    if (freezeMassObjects && !primarySkelXml.empty() && !allMetaBodies.empty()) {
        std::unordered_set<std::string> nullBodies;
        std::unordered_set<std::string> skelBodies;
        collectMetaBodiesForJointTag(primarySkelXml, "Null", nullBodies);
        collectMetaBodiesForJointTag(primarySkelXml, "SkeletalJoint", skelBodies);
        for (const auto& sb : skelBodies) nullBodies.erase(sb);
        allMetaBodies = freezeMassObjectMetaBodies(allMetaBodies, nullBodies, &res.massObjectsFrozen);
    }

    // Assemble final merged UTF-8 .elc XML document in exact CharacterData::saveToXml (0x005A2FB0) order
    std::string out;
    out.reserve(allChildNodes.size() + allMarkers.size() + allRelationships.size() +
                allMetaBodies.size() + primarySkelXml.size() + 2048);
    out += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out += rootOpen + "\n";
    if (!allChildNodes.empty()) {
        out += "\t<ChildNodes>\n" + allChildNodes + "\t</ChildNodes>\n";
    }
    if (!allMarkers.empty()) {
        out += "\t<Markers>\n" + allMarkers + "\t</Markers>\n";
    }
    if (!allRelationships.empty()) {
        out += "\t<Relationships>\n" + allRelationships + "\t</Relationships>\n";
    }
    if (!allMetaBodies.empty()) {
        out += "\t<MetaBodies>\n" + allMetaBodies + "\t</MetaBodies>\n";
    }
    if (!primarySkelXml.empty()) {
        out += "\t" + primarySkelXml + "\n";
    }
    out += "\t<ExpressionManager/>\n";
    out += "\t<VirtualMuscleSelection/>\n";
    out += "</Character>\n";

    res.mergedXml = std::move(out);
    res.ok = true;
    return res;
}

#ifndef REENDO_MERGE_CHAR_CORE_ONLY

static constexpr uintptr_t kVtblEnvironmentChar = 0x0095ECFC; // EnvironmentCharacter::vftable
static constexpr uintptr_t kAddrGetWorld        = 0x00594000;
static constexpr uintptr_t kAddrRtDynamicCast   = 0x006A6E9E;
static constexpr uintptr_t kRttiObjectNode      = 0x00A2E2BC;
static constexpr uintptr_t kRttiCharacterData   = 0x00A2FB54;
static constexpr uintptr_t kIatMsvc8StrCtorDef  = 0x00924FE8;
static constexpr uintptr_t kIatMsvc8StrCStr     = 0x00924FF0;
static constexpr uintptr_t kIatMsvc8StrDtor     = 0x00924FF4;

typedef void*       (__cdecl    *FnGetWorld)();
typedef void*       (__cdecl    *FnRtDynCast)(void* ptr, int vfDelta, void* srcType, void* dstType, int isRef);
typedef void        (__fastcall *FnCharSaveToString)(void* charData, void* edx, void* outMsvc8Str, uint8_t writeVer);
typedef void*       (__fastcall *FnMsvc8CtorDef)(void* str, void* edx);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* str, void* edx);
typedef void        (__fastcall *FnMsvc8Dtor)(void* str, void* edx);

static bool sehSerializeCharacterToXml(void* charPtr, bool isEnv, std::string& outXml) {
    alignas(8) uint8_t strBuf[64];
    memset(strBuf, 0, sizeof(strBuf));
    auto fnCtorDef = *reinterpret_cast<FnMsvc8CtorDef const*>(kIatMsvc8StrCtorDef);
    auto fnCStr    = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
    auto fnDtor    = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
    if (!charPtr || !fnCtorDef || !fnCStr || !fnDtor) return false;

    const char* raw = nullptr;
    bool ok = false;
    fnCtorDef(strBuf, nullptr);
    if (isEnv) InterlockedIncrement(&EndorphinEnvGraphics::g_inSaveEnvironment);
    __try {
        void** vtbl = *reinterpret_cast<void***>(charPtr);
        if (vtbl && vtbl[0x10 / 4]) {
            reinterpret_cast<FnCharSaveToString>(vtbl[0x10 / 4])(charPtr, nullptr, strBuf, 1);
            raw = fnCStr(strBuf, nullptr);
            if (raw && raw[0]) ok = true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    if (isEnv) InterlockedDecrement(&EndorphinEnvGraphics::g_inSaveEnvironment);

    if (ok && raw) outXml.assign(raw);
    fnDtor(strBuf, nullptr);
    return ok;
}

static size_t sehCollectAllSceneMergeSources(void** outPtrs, bool* outIsEnv, size_t maxOut) {
    size_t count = 0;
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        if (!world) return 0;
        const uint8_t* wb = reinterpret_cast<const uint8_t*>(world);
        auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);

        auto addUnique = [&](void* ptr, bool isEnv) {
            if (!ptr || count >= maxOut) return;
            for (size_t j = 0; j < count; ++j) {
                if (outPtrs[j] == ptr) return;
            }
            outPtrs[count]  = ptr;
            outIsEnv[count] = isEnv;
            ++count;
        };

        // 1. Collect all CharacterData* in World+0x80..0x84
        void* const* cBeg = *reinterpret_cast<void* const* const*>(wb + 0x80);
        void* const* cEnd = *reinterpret_cast<void* const* const*>(wb + 0x84);
        if (cBeg && cEnd && cEnd > cBeg) {
            size_t n = static_cast<size_t>(cEnd - cBeg);
            if (n > 256) n = 256;
            for (size_t i = 0; i < n; ++i) {
                if (!cBeg[i]) continue;
                void* ch = dynCast(cBeg[i], 0,
                                   reinterpret_cast<void*>(kRttiObjectNode),
                                   reinterpret_cast<void*>(kRttiCharacterData), 0);
                if (!ch) continue;
                bool isEnv = (*reinterpret_cast<const uintptr_t*>(ch) == kVtblEnvironmentChar);
                addUnique(ch, isEnv);
            }
        }

        // 2. Also check World+0x23C..0x240 for EnvironmentCharacter (in case it's only listed there)
        void* const* wBeg = *reinterpret_cast<void* const* const*>(wb + 0x23C);
        void* const* wEnd = *reinterpret_cast<void* const* const*>(wb + 0x240);
        if (wBeg && wEnd && wEnd > wBeg) {
            size_t n = static_cast<size_t>(wEnd - wBeg);
            if (n > 64) n = 64;
            for (size_t i = 0; i < n; ++i) {
                if (!wBeg[i]) continue;
                bool isEnv = (*reinterpret_cast<const uintptr_t*>(wBeg[i]) == kVtblEnvironmentChar);
                if (isEnv) addUnique(wBeg[i], true);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return count;
}

#endif // !REENDO_MERGE_CHAR_CORE_ONLY

} // namespace EndorphinMergeChar
