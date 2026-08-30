// gd_arc_browser - Grim Dawn .arc archive and .arz database browser.
//
//   +---------------------+---------------------------------+
//   |                     | Preview |Structure|Refs| Hex    |
//   |  structure /        +---------------------------------+
//   |  category tree      |  the selected tab               |
//   +---------------------+---------------------------------+
//   | status bar                                            |
//
// The divider is draggable. The tree mixes two kinds of node: the parsed
// archive structure (header fields, TOC tables) and the file listing grouped by
// asset category and then by directory. The right hand pane is tabbed:
//
//   Preview      the asset itself -- texture, mesh, sound, video, level map,
//                or rendered text, whichever the payload turns out to be
//   Structure    what was parsed: entry metadata, header fields, the annotated
//                record dump, the map's recognised sections
//   References   the assets this thing names, previewable in place
//   Hex          the raw bytes, always
//
// Ctrl+1..4 switch tabs; so does clicking one.

#include "arc.hpp"
#include "arz.hpp"
#include "audio.hpp"
#include "gameres.hpp"
#include "hexview.hpp"
#include "imageview.hpp"
#include "lz4_block.hpp"
#include "map.hpp"
#include "mapview.hpp"
#include "media.hpp"
#include "mediaview.hpp"
#include "anm.hpp"
#include "cnv.hpp"
#include "fnt.hpp"
#include "mesh.hpp"
#include "pfx.hpp"
#include "qst.hpp"
#include "meshview.hpp"
#include "shaderpack.hpp"
#include "texture.hpp"
#include "tpl.hpp"
#include "video.hpp"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <windowsx.h>   // GET_X_LPARAM / GET_Y_LPARAM

#include <algorithm>
#include <cstring>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")

namespace fs = std::filesystem;
using namespace gdarc;

namespace {

enum : int {
    ID_TREE = 1001,
    ID_STRUCT = 1002,
    ID_HEX = 1003,
    ID_STATUS = 1004,
    ID_IMAGE = 1005,
    ID_MESH = 1006,
    ID_MEDIA = 1007,
    ID_TABS = 1008,
    ID_TEXT = 1009,
    ID_REFS = 1010,
    ID_MAP = 1011,
    ID_SEARCH = 1012,
    ID_SEARCH_BTN = 1013,
    ID_SEARCH_TYPE = 1014,
    ID_RESULTS = 1015,

    IDM_OPEN = 2001,
    IDM_EXTRACT = 2002,
    IDM_EXTRACT_ALL = 2003,
    IDM_EXIT = 2004,
    IDM_ABOUT = 2005,
    IDM_PLAY = 2007,
    IDM_STOP = 2008,
    IDM_OPEN_EXTERNAL = 2009,
    IDM_GAME_SHADER = 2010,
    IDM_TAB_PREVIEW = 2011,
    IDM_TAB_STRUCT = 2012,
    IDM_TAB_REFS = 2013,
    IDM_TAB_HEX = 2014,
    IDM_MOUNT = 2015,
    IDM_OPEN_FOLDER = 2016,

    // Texture viewer. These drive the same state the viewer's own toolbar
    // does, rather than a second copy of it.
    IDM_TEX_ZOOM_IN = 2100,
    IDM_TEX_ZOOM_OUT = 2101,
    IDM_TEX_FIT = 2102,
    IDM_TEX_100 = 2103,
    IDM_TEX_ROT_CW = 2104,
    IDM_TEX_ROT_CCW = 2105,
    IDM_TEX_ROT_180 = 2106,
    IDM_TEX_ROT_RESET = 2107,
    IDM_TEX_RGBA = 2108,
    IDM_TEX_RGB = 2109,
    IDM_TEX_ALPHA = 2110,
    IDM_TEX_CHECKER = 2111,
    IDM_TEX_INFO = 2112,
    IDM_TEX_RESET = 2113,

    IDM_SEARCH_RUN = 2120,
    IDM_SEARCH_CLEAR = 2121,
    IDM_SEARCH_FOCUS = 2122,
};

// Which child fills the Preview tab for the current selection.
enum class ViewMode { Text, Image, Mesh, Media, Map };

// The tabs of the right hand pane, in order.
enum class Tab { Preview = 0, Structure = 1, References = 2, Hex = 3 };

constexpr int kSplitterW = 6;
constexpr int kMinPane = 120;
constexpr int kTabH = 26;

// An asset this selection names. `record` marks a reference into the open
// database rather than into an archive, which is followed by selecting the
// record instead of decoding bytes.
struct Reference {
    std::string field;      // which field named it, or "" for a structural one
    std::string path;
    bool record{false};
    bool resolvable{false};
};

enum class NodeKind { Root, Group, HeaderField, Table, Category, Folder, File, Record,
                      Mounted, MountFolder };

struct Node {
    NodeKind kind{NodeKind::Group};
    std::size_t entry{static_cast<std::size_t>(-1)};   // index into Archive::entries()
    std::size_t offset{0};                             // structural byte range
    std::size_t length{0};
    std::string detail;                                // preview text for non-file nodes
};

// ---------------------------------------------------------------------------
// small helpers
// ---------------------------------------------------------------------------

std::wstring widen(std::string_view s)
{
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                        nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string narrow(std::wstring_view s)
{
    if (s.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                        nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                          out.data(), n, nullptr, nullptr);
    return out;
}

// Archive paths mix separators and casing freely.
std::string canon(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s) out += char(std::tolower(static_cast<unsigned char>(c == '\\' ? '/' : c)));
    return out;
}

const FileEntry* find_entry(const Archive& a, std::string_view path)
{
    const std::string want = canon(path);
    for (const auto& e : a.entries())
        if (canon(e.name) == want) return &e;
    return nullptr;
}

std::string human_size(std::uint64_t n)
{
    constexpr const char* unit[]{"B", "KB", "MB", "GB"};
    double v = static_cast<double>(n);
    int u = 0;
    while (v >= 1024.0 && u < 3) { v /= 1024.0; ++u; }
    return u == 0 ? std::format("{} B", n) : std::format("{:.1f} {}", v, unit[u]);
}

std::string format_filetime(std::uint64_t ft)
{
    if (ft == 0) return "(none)";
    FILETIME f{static_cast<DWORD>(ft & 0xFFFFFFFFu), static_cast<DWORD>(ft >> 32)};
    SYSTEMTIME st{};
    if (!::FileTimeToSystemTime(&f, &st)) return std::format("raw 0x{:016X}", ft);
    return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02} UTC",
                       st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

// Sniffs the payload so the preview can say something useful about binaries.
std::string_view sniff_format(std::span<const std::uint8_t> d)
{
    auto has = [&](std::string_view m) {
        return d.size() >= m.size() &&
               std::equal(m.begin(), m.end(), reinterpret_cast<const char*>(d.data()));
    };
    if (is_pfx(d)) return "Grim Dawn particle effect (PFX)";
    if (has("QST2")) return "Grim Dawn quest (QST2)";
    if (has("MSH"))  return "Grim Dawn mesh (MSH)";
    if (has("ANM"))  return "Grim Dawn animation (ANM)";
    if (has("TEX"))  return "Grim Dawn texture (TEX)";
    if (has("SSH"))  return "Grim Dawn shader collection (SSH)";
    if (has("CNV "))  return "Grim Dawn conversation (CNV)";
    if (has("FNTX") || has("FNTD")) return "Grim Dawn font (FNT)";
    if (has("ARC"))  return "nested ARC archive";
    if (has("DDS ")) return "DirectDraw surface (DDS)";
    if (has("OggS")) return "Ogg bitstream";
    if (has("RIFF")) return "RIFF (WAV)";
    if (has("\x89PNG")) return "PNG image";
    if (d.size() > 2 && d[0] == 0xFF && d[1] == 0xD8) return "JPEG image";
    return {};
}

bool looks_textual(std::span<const std::uint8_t> d)
{
    const std::size_t n = std::min<std::size_t>(d.size(), 4096);
    if (n == 0) return false;
    std::size_t ok = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t b = d[i];
        if (b == '\t' || b == '\r' || b == '\n' || (b >= 0x20 && b < 0x7F)) ++ok;
        else if (b >= 0x80) ++ok;                  // tolerate latin-1 / utf-8
    }
    return ok * 100 / n >= 92;
}

// ---------------------------------------------------------------------------
// application window
// ---------------------------------------------------------------------------

class App {
public:
    explicit App(HINSTANCE inst) : inst_(inst) {}

    bool create(int show, const std::wstring& openPath);
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    [[nodiscard]] WNDPROC search_prev_proc() const noexcept { return searchPrevProc_; }

private:
    LRESULT handle(HWND, UINT, WPARAM, LPARAM);

    void build_children(HWND);
    void layout();
    void open_dialog();
    void load(const std::wstring& path);
    void rebuild_tree();
    void rebuild_db_tree();
    void rebuild_mount_tree();
    void open_folder_dialog();
    void load_folder(const std::wstring& path);
    Template load_record_template(const std::vector<DbField>& fields);
    void on_select(HTREEITEM item);
    void extract_selected();
    void extract_all();
    void set_status(int part, std::string_view text);
    void set_text(HWND edit, std::string_view text);
    void set_structure(std::string_view text) { set_text(struct_, text); }
    void set_content(std::string_view text) { set_text(text_, text); }
    void set_view_mode(ViewMode m);
    void set_tab(Tab t);
    void apply_visibility();
    void show_media(const std::string& name, std::string metadata);
    void show_map(const std::string& name, std::string& metadata,
                  std::vector<Reference>& refs);
    void load_loose_file(const std::wstring& path);
    void play_current();
    void open_current_externally();
    std::vector<std::uint8_t> lookup(const std::string& path);
    Archive* aux_archive(const std::string& name);

    // Presents an already-extracted payload: picks the viewer, fills the
    // content and hex tabs, and leaves `metadata` for the structure tab. Used
    // both by tree selection and by following a reference.
    void present(const std::string& name, std::string metadata);

    // --- search ---------------------------------------------------------
    // Deliberately not incremental: it runs when Enter is pressed or the
    // button is clicked, and at no other time. A 115,000 path mount rebuilt
    // per keystroke is both slow and unusable, because the list moves under
    // you while you are still saying what you want.
    void build_search_bar(HWND);
    void run_search();
    void clear_search();
    void open_result(int index);
    void layout_left_pane(int width, int height);

    void mount_resources();
    bool resolvable(const std::string& path);
    void set_references(std::vector<Reference> refs);
    void collect_record_refs(const std::vector<DbField>& fields, const Template* tpl);
    void follow_reference(int index);

    HTREEITEM add(HTREEITEM parent, std::string_view label, Node node);

    HINSTANCE inst_{};
    HWND main_{}, tree_{}, tabs_{}, text_{}, struct_{}, refs_{}, hex_{}, status_{};
    HWND image_{}, mesh_{}, media_{}, map_{};
    HWND search_{}, searchBtn_{}, searchType_{}, results_{};
    HFONT uiFont_{}, monoFont_{};

    Archive arc_;
    Database db_;                            // opened instead of arc_ for an .arz
    Archive templates_;                      // database/templates.arc, opened on demand
    GameResources game_;                     // every archive in the install, for refs
    std::deque<Node> nodes_;                 // stable addresses for TVITEM lParam
    std::vector<std::uint8_t> blob_;         // currently previewed payload
    std::string blobName_;                   // archive path of blob_
    ViewMode mode_{ViewMode::Text};
    Tab tab_{Tab::Preview};

    bool mounted_{false};                    // browsing the whole mount, not one archive
    std::vector<Reference> refList_;
    std::map<std::string, HTREEITEM> recordItems_;   // record path -> tree node

    // Meshes name shaders and textures by paths whose first component is a
    // sibling archive ("Shaders/foo.ssh" lives in Shaders.arc), so those get
    // opened on demand and kept for the session.
    std::map<std::string, std::unique_ptr<Archive>> aux_;

    int splitX_{300};
    bool dragX_{false};

    // One entry per row of the results list. `mounted` distinguishes an index
    // into the mount table from one into the open archive's entry table.
    struct SearchHit {
        std::string path;
        std::size_t index{0};
        bool mounted{false};
        bool record{false};
    };
    std::vector<SearchHit> hits_;
    bool searching_{false};
    WNDPROC searchPrevProc_{nullptr};
};

App* g_app = nullptr;

HTREEITEM App::add(HTREEITEM parent, std::string_view label, Node node)
{
    nodes_.push_back(std::move(node));
    const std::wstring text = widen(label);

    TVINSERTSTRUCTW is{};
    is.hParent = parent;
    is.hInsertAfter = TVI_LAST;
    is.item.mask = TVIF_TEXT | TVIF_PARAM;
    is.item.pszText = const_cast<LPWSTR>(text.c_str());
    is.item.lParam = reinterpret_cast<LPARAM>(&nodes_.back());
    return TreeView_InsertItem(tree_, &is);
}

void App::build_children(HWND hwnd)
{
    main_ = hwnd;

    uiFont_ = ::CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_SWISS, L"Segoe UI");
    monoFont_ = ::CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    tree_ = ::CreateWindowExW(WS_EX_CLIENTEDGE, WC_TREEVIEWW, nullptr,
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASBUTTONS |
                              TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS,
                              0, 0, 10, 10, hwnd,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TREE)),
                              inst_, nullptr);
    ::SendMessageW(tree_, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont_), TRUE);

    build_search_bar(hwnd);

    tabs_ = ::CreateWindowExW(0, WC_TABCONTROLW, nullptr,
                              WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | TCS_FOCUSNEVER,
                              0, 0, 10, kTabH, hwnd,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TABS)),
                              inst_, nullptr);
    ::SendMessageW(tabs_, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont_), TRUE);
    {
        const wchar_t* names[]{L"Preview", L"Structure", L"References", L"Hex"};
        for (int i = 0; i < 4; ++i) {
            TCITEMW ti{};
            ti.mask = TCIF_TEXT;
            ti.pszText = const_cast<LPWSTR>(names[i]);
            TabCtrl_InsertItem(tabs_, i, &ti);
        }
    }

    auto make_edit = [&](int id) {
        HWND h = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", nullptr,
                                   WS_CHILD | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                                   ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                                   0, 0, 10, 10, hwnd,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                   inst_, nullptr);
        ::SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(monoFont_), TRUE);
        return h;
    };
    text_ = make_edit(ID_TEXT);        // rendered text, inside the Preview tab
    struct_ = make_edit(ID_STRUCT);    // the Structure tab

    refs_ = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
                              WS_CHILD | WS_VSCROLL | WS_HSCROLL | LBS_NOTIFY |
                              LBS_NOINTEGRALHEIGHT,
                              0, 0, 10, 10, hwnd,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_REFS)),
                              inst_, nullptr);
    ::SendMessageW(refs_, WM_SETFONT, reinterpret_cast<WPARAM>(monoFont_), TRUE);

    imageview_register(inst_);
    image_ = imageview_create(hwnd, inst_, ID_IMAGE);   // created hidden

    meshview_register(inst_);
    mesh_ = meshview_create(hwnd, inst_, ID_MESH);      // created hidden

    mediaview_register(inst_);
    media_ = mediaview_create(hwnd, inst_, ID_MEDIA);   // created hidden

    mapview_register(inst_);
    map_ = mapview_create(hwnd, inst_, ID_MAP);         // created hidden

    hexview_register(inst_);
    hex_ = hexview_create(hwnd, inst_, ID_HEX);
    ::ShowWindow(hex_, SW_HIDE);

    status_ = ::CreateWindowExW(0, STATUSCLASSNAMEW, nullptr,
                                WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                                0, 0, 0, 0, hwnd,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_STATUS)),
                                inst_, nullptr);
    int parts[]{380, 620, -1};
    ::SendMessageW(status_, SB_SETPARTS, 3, reinterpret_cast<LPARAM>(parts));
    set_status(0, "No archive loaded");
    set_status(1, "");
    set_status(2, "File > Open to begin");
}

// The Enter key inside a single line EDIT is not otherwise reported to the
// parent, and Enter is half the point of the search box, so the control is
// subclassed for exactly that key and passes everything else through.
LRESULT CALLBACK search_edit_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

void App::build_search_bar(HWND hwnd)
{
    search_ = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", nullptr,
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                0, 0, 10, 10, hwnd,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SEARCH)),
                                inst_, nullptr);
    ::SendMessageW(search_, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont_), TRUE);
    ::SendMessageW(search_, EM_SETCUEBANNER, TRUE,
                   reinterpret_cast<LPARAM>(L"Search paths -- Enter or the button"));
    searchPrevProc_ = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(
        search_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&search_edit_proc)));

    searchType_ = ::CreateWindowExW(0, WC_COMBOBOXW, nullptr,
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                                    CBS_DROPDOWNLIST,
                                    0, 0, 10, 220, hwnd,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SEARCH_TYPE)),
                                    inst_, nullptr);
    ::SendMessageW(searchType_, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont_), TRUE);
    ::SendMessageW(searchType_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"All types"));
    for (int i = 0; i < int(Category::Count); ++i) {
        const std::wstring w = widen(category_name(Category(i)));
        ::SendMessageW(searchType_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    }
    ::SendMessageW(searchType_, CB_SETCURSEL, 0, 0);

    searchBtn_ = ::CreateWindowExW(0, L"BUTTON", L"Search",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   0, 0, 10, 10, hwnd,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SEARCH_BTN)),
                                   inst_, nullptr);
    ::SendMessageW(searchBtn_, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont_), TRUE);

    // Results replace the tree in the left pane while a search is showing, so
    // the tree keeps its expansion state and comes back untouched.
    results_ = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
                                 WS_CHILD | WS_VSCROLL | WS_HSCROLL | LBS_NOTIFY |
                                 LBS_NOINTEGRALHEIGHT,
                                 0, 0, 10, 10, hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RESULTS)),
                                 inst_, nullptr);
    ::SendMessageW(results_, WM_SETFONT, reinterpret_cast<WPARAM>(monoFont_), TRUE);
}

void App::layout_left_pane(int width, int height)
{
    constexpr int kBarH = 24;
    constexpr int kGap = 3;
    const int btnW = 62;
    const int typeW = std::min(110, std::max(70, (width - btnW - kGap * 3) / 3));
    const int editW = std::max(40, width - typeW - btnW - kGap * 3);

    int x = 0;
    ::MoveWindow(search_, x, 0, editW, kBarH, TRUE);
    x += editW + kGap;
    ::MoveWindow(searchType_, x, 0, typeW, 220, TRUE);
    x += typeW + kGap;
    ::MoveWindow(searchBtn_, x, 0, btnW, kBarH, TRUE);

    const int bodyY = kBarH + kGap;
    const int bodyH = std::max(0, height - bodyY);
    ::MoveWindow(tree_, 0, bodyY, width, bodyH, TRUE);
    ::MoveWindow(results_, 0, bodyY, width, bodyH, TRUE);
    ::ShowWindow(tree_, searching_ ? SW_HIDE : SW_SHOW);
    ::ShowWindow(results_, searching_ ? SW_SHOW : SW_HIDE);
}

void App::layout()
{
    RECT rc{};
    ::GetClientRect(main_, &rc);

    RECT sb{};
    ::SendMessageW(status_, WM_SIZE, 0, 0);
    ::GetWindowRect(status_, &sb);
    const int sbH = sb.bottom - sb.top;
    const int H = rc.bottom - sbH;
    const int W = rc.right;

    splitX_ = std::clamp(splitX_, kMinPane, std::max(kMinPane, W - kMinPane - kSplitterW));

    const int rightX = splitX_ + kSplitterW;
    const int rightW = std::max(0, W - rightX);
    const int bodyY = kTabH;
    const int bodyH = std::max(0, H - kTabH);

    layout_left_pane(splitX_, H);
    ::MoveWindow(tabs_, rightX, 0, rightW, kTabH, TRUE);

    for (HWND h : {text_, struct_, refs_, image_, mesh_, media_, map_, hex_})
        ::MoveWindow(h, rightX, bodyY, rightW, bodyH, TRUE);
}

void App::set_view_mode(ViewMode m)
{
    mode_ = m;
    apply_visibility();
}

void App::set_tab(Tab t)
{
    tab_ = t;
    if (TabCtrl_GetCurSel(tabs_) != int(t)) TabCtrl_SetCurSel(tabs_, int(t));
    apply_visibility();
}

// Exactly one child is visible: the one the active tab names, and inside the
// Preview tab the one the payload's view mode names.
void App::apply_visibility()
{
    const bool preview = tab_ == Tab::Preview;
    ::ShowWindow(text_, preview && mode_ == ViewMode::Text ? SW_SHOW : SW_HIDE);
    ::ShowWindow(image_, preview && mode_ == ViewMode::Image ? SW_SHOW : SW_HIDE);
    ::ShowWindow(mesh_, preview && mode_ == ViewMode::Mesh ? SW_SHOW : SW_HIDE);
    ::ShowWindow(media_, preview && mode_ == ViewMode::Media ? SW_SHOW : SW_HIDE);
    ::ShowWindow(map_, preview && mode_ == ViewMode::Map ? SW_SHOW : SW_HIDE);
    ::ShowWindow(struct_, tab_ == Tab::Structure ? SW_SHOW : SW_HIDE);
    ::ShowWindow(refs_, tab_ == Tab::References ? SW_SHOW : SW_HIDE);
    ::ShowWindow(hex_, tab_ == Tab::Hex ? SW_SHOW : SW_HIDE);
}

void App::set_status(int part, std::string_view text)
{
    const std::wstring w = widen(text);
    ::SendMessageW(status_, SB_SETTEXTW, static_cast<WPARAM>(part),
                   reinterpret_cast<LPARAM>(w.c_str()));
}

void App::set_text(HWND edit, std::string_view text)
{
    // EDIT wants CRLF; archive text is mostly CRLF already but decompressed
    // payloads can be LF-only and would render as one long line.
    std::string fixed;
    fixed.reserve(text.size() + text.size() / 16);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r')) fixed += '\r';
        fixed += text[i];
    }
    ::SetWindowTextW(edit, widen(fixed).c_str());
}

void App::open_dialog()
{
    wchar_t buf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = main_;
    ofn.lpstrFilter = L"Archives and databases (*.arc;*.arz)\0*.arc;*.arz\0"
                      L"Grim Dawn archives (*.arc)\0*.arc\0"
                      L"Grim Dawn databases (*.arz)\0*.arz\0"
                      L"Level maps (*.map)\0*.map\0"
                      L"Sound and video (*.ogg;*.wav)\0*.ogg;*.wav\0"
                      L"All files\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (::GetOpenFileNameW(&ofn)) load(buf);
}

// Mounts a folder and browses everything under it as one tree. Point it at a
// game install and it mounts all 73 archives and every database; point it at a
// mod or a folder of extracted files and it takes what is there.
void App::load_folder(const std::wstring& path)
{
    set_status(0, "mounting...");
    set_status(1, "");
    set_status(2, narrow(path));
    ::UpdateWindow(status_);

    const DWORD t0 = ::GetTickCount();
    arc_.close();
    db_.close();
    aux_.clear();
    blob_.clear();
    blobName_.clear();
    game_.clear();
    game_.mount_folder(fs::path{path});

    if (!game_.ready()) {
        ::MessageBoxW(main_, L"Nothing to mount was found under that folder.",
                      L"gd_arc_browser", MB_ICONINFORMATION | MB_OK);
        set_status(0, "nothing mounted");
        return;
    }

    mounted_ = true;
    const DWORD mountMs = ::GetTickCount() - t0;
    rebuild_mount_tree();

    std::uint64_t bytes = 0;
    for (const MountedFile& f : game_.files()) bytes += f.size;

    set_status(0, narrow(game_.root().filename().wstring()));
    set_status(1, std::format("{} files  |  {} archives  |  {} databases",
                              game_.file_count(), game_.archive_count(),
                              game_.database_count()));
    set_status(2, std::format("{} of assets, mounted in {} ms, tree built in {} ms",
                              human_size(bytes), mountMs,
                              static_cast<unsigned long>(::GetTickCount() - t0) - mountMs));
    ::SetWindowTextW(main_, (L"gd_arc_browser - " + path).c_str());
}

void App::open_folder_dialog()
{
    wchar_t dir[MAX_PATH]{};
    BROWSEINFOW bi{};
    bi.hwndOwner = main_;
    bi.pszDisplayName = dir;
    bi.lpszTitle = L"Choose a game install, a mod, or any folder of assets";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;

    LPITEMIDLIST idl = ::SHBrowseForFolderW(&bi);
    if (!idl) return;
    wchar_t rootPath[MAX_PATH]{};
    const bool ok = ::SHGetPathFromIDListW(idl, rootPath);
    ::CoTaskMemFree(idl);
    if (ok) load_folder(rootPath);
}

// Opens a file that is neither an archive nor a database: the game's only
// video lives at video/Intro.ogg, outside any archive, and an asset extracted
// to disk earlier should open the same way it does from inside one.
void App::load_loose_file(const std::wstring& path)
{
    std::ifstream f(fs::path{path}, std::ios::binary | std::ios::ate);
    const std::streamoff size = f ? std::streamoff(f.tellg()) : -1;
    if (size < 0) {
        ::MessageBoxW(main_, L"Could not read that file.", L"gd_arc_browser",
                      MB_ICONERROR | MB_OK);
        return;
    }
    f.seekg(0);
    blob_.assign(std::size_t(size), 0);
    f.read(reinterpret_cast<char*>(blob_.data()), std::streamsize(blob_.size()));

    arc_.close();
    nodes_.clear();
    recordItems_.clear();
    TreeView_DeleteAllItems(tree_);

    const std::string leaf = narrow(fs::path{path}.filename().wstring());
    // present() sniffs the payload, so a loose .map, .tex or .msh dropped on
    // the app opens in its own viewer rather than only sound and video.
    present(leaf, std::format("{}\n{}\n\npath        : {}\nsize        : {} ({} bytes)\n",
                              leaf, std::string(std::min<std::size_t>(leaf.size(), 100), '-'),
                              narrow(path), human_size(blob_.size()), blob_.size()));

    set_status(0, leaf);
    set_status(1, std::format("{} bytes", blob_.size()));
    ::SetWindowTextW(main_, (L"gd_arc_browser - " + path).c_str());
}

// The record database. Records are grouped by their directory path, which is
// how the .dbr files they came from were laid out.
void App::rebuild_db_tree()
{
    nodes_.clear();
    recordItems_.clear();
    TreeView_DeleteAllItems(tree_);

    const ArzHeader& h = db_.header();
    HTREEITEM root = add(nullptr, narrow(db_.path().filename().wstring()),
        Node{.kind = NodeKind::Root, .offset = 0, .length = db_.raw().size(),
             .detail = db_.summary()});

    add(root, std::format("Header  (0x00 - 0x{:X})", kArzHeaderSize),
        Node{.kind = NodeKind::Group, .offset = 0, .length = kArzHeaderSize,
             .detail = std::format(
                 "ARZ header, 24 bytes. There is no magic; the tables having to\n"
                 "meet end to end and account for the file is the check.\n\n"
                 "  +0x00 uint16 unknown           {}\n"
                 "  +0x02 uint16 version           {}\n"
                 "  +0x04 uint32 recordTableStart  0x{:X}\n"
                 "  +0x08 uint32 recordTableSize   {}\n"
                 "  +0x0C uint32 recordCount       {}\n"
                 "  +0x10 uint32 stringTableStart  0x{:X}\n"
                 "  +0x14 uint32 stringTableSize   {}\n",
                 h.unknown, h.version, h.recordTableStart, h.recordTableSize,
                 h.recordCount, h.stringTableStart, h.stringTableSize)});

    add(root, std::format("Record table  ({} entries)", h.recordCount),
        Node{.kind = NodeKind::Table, .offset = h.recordTableStart, .length = h.recordTableSize,
             .detail = "Variable length, because the class name is stored inline:\n\n"
                       "  uint32 nameIndex        into the string table\n"
                       "  uint32 classLength\n"
                       "  char   className[classLength]\n"
                       "  uint32 offset           from the end of the header\n"
                       "  uint32 compressedSize\n"
                       "  uint32 decompressedSize\n"
                       "  uint64 fileTime         Windows FILETIME\n"});

    add(root, std::format("String table  ({} strings)", db_.strings().size()),
        Node{.kind = NodeKind::Table, .offset = h.stringTableStart, .length = h.stringTableSize,
             .detail = "  uint32 count\n  repeat: uint32 length, char text[length]\n\n"
                       "Field names, record paths and every string value are\n"
                       "indices into this table."});

    add(root, "Footer  (16 bytes)",
        Node{.kind = NodeKind::Table, .offset = db_.raw().size() - kArzFooterSize,
             .length = kArzFooterSize,
             .detail = "The trailing 16 bytes. Meaning unknown."});

    HTREEITEM recs = add(root, std::format("Records  ({})", db_.records().size()),
        Node{.kind = NodeKind::Group,
             .detail = "Every record, grouped by the directory of its .dbr path."});

    // Records already come out of the file in path order often enough, but not
    // always, so sort a view of them rather than trusting that.
    std::vector<const DbRecord*> list;
    list.reserve(db_.records().size());
    for (const DbRecord& r : db_.records()) list.push_back(&r);
    std::ranges::sort(list, [](auto* a, auto* b) { return a->name < b->name; });

    std::map<std::string, HTREEITEM> dirs;
    for (const DbRecord* r : list) {
        HTREEITEM parent = recs;
        std::size_t start = 0;
        while (true) {
            const std::size_t slash = r->name.find_first_of("/\\", start);
            if (slash == std::string::npos) break;
            const std::string acc = r->name.substr(0, slash);
            auto it = dirs.find(acc);
            if (it == dirs.end()) {
                HTREEITEM d = add(parent, r->name.substr(start, slash - start),
                                  Node{.kind = NodeKind::Folder, .detail = acc});
                it = dirs.emplace(acc, d).first;
            }
            parent = it->second;
            start = slash + 1;
        }
        // Kept so a reference naming this record can jump straight to it.
        recordItems_.emplace(canon(r->name),
                             add(parent, r->name.substr(start),
                                 Node{.kind = NodeKind::Record, .entry = r->index}));
    }

    TreeView_Expand(tree_, root, TVE_EXPAND);
}

// The whole mount as one tree: every archive, every database and any loose
// file below the folder, grouped by asset category and then by directory,
// exactly the way a single archive is. This is the point of mounting -- an
// install is 73 archives and finding an asset should not mean knowing which
// one it is in.
void App::rebuild_mount_tree()
{
    ::SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree_);
    nodes_.clear();
    recordItems_.clear();

    const auto& all = game_.files();

    std::uint64_t bytes = 0;
    for (const MountedFile& f : all) bytes += f.size;

    HTREEITEM root = add(nullptr, narrow(game_.root().filename().wstring()),
        Node{.kind = NodeKind::Root,
             .detail = std::format(
                 "{}\n\n{}\n\n"
                 "Every archive, database and loose file below this folder, mounted into\n"
                 "one namespace and grouped the way a single archive is.\n\n"
                 "archives    : {}\ndatabases   : {}\nfiles       : {}\ntotal size  : {}\n\n"
                 "Archives mount at their own name -- Creatures.arc is \"creatures/\" --\n"
                 "which is how a record's \"creatures/enemies/x.msh\" resolves without\n"
                 "knowing the archive. Database records appear as their .dbr paths.\n",
                 narrow(game_.root().wstring()), game_.describe(), game_.archive_count(),
                 game_.database_count(), all.size(), human_size(bytes))});

    // Sort a view rather than the table: the table's order is the mount order,
    // which is what a file index refers to.
    std::vector<std::uint32_t> order(all.size());
    for (std::uint32_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::sort(order, [&](std::uint32_t a, std::uint32_t b) {
        const Category ca = classify(all[a].path), cb = classify(all[b].path);
        if (ca != cb) return ca < cb;
        return all[a].path < all[b].path;
    });

    HTREEITEM catNode = nullptr;
    Category current = Category::Count;
    std::map<std::string, HTREEITEM> dirs;

    for (std::uint32_t i : order) {
        const MountedFile& f = all[i];
        const Category cat = classify(f.path);
        if (cat != current || !catNode) {
            std::size_t n = 0;
            std::uint64_t raw = 0;
            for (const MountedFile& g : all)
                if (classify(g.path) == cat) { ++n; raw += g.size; }
            catNode = add(root, std::format("{}  ({}, {})", category_name(cat), n,
                                            human_size(raw)),
                          Node{.kind = NodeKind::Category,
                               .detail = std::format("{} files, {} uncompressed, across the "
                                                     "whole mount.", n, human_size(raw))});
            current = cat;
            dirs.clear();
        }

        HTREEITEM parent = catNode;
        std::size_t start = 0;
        while (true) {
            const std::size_t slash = f.path.find('/', start);
            if (slash == std::string::npos) break;
            const std::string acc = f.path.substr(0, slash);
            auto it = dirs.find(acc);
            if (it == dirs.end()) {
                HTREEITEM d = add(parent, f.path.substr(start, slash - start),
                                  Node{.kind = NodeKind::MountFolder, .detail = acc});
                it = dirs.emplace(acc, d).first;
            }
            parent = it->second;
            start = slash + 1;
        }

        // No detail string: the mount table already holds the path, and at
        // 115,000 files a second copy per node is megabytes for nothing.
        HTREEITEM leaf = add(parent, f.path.substr(start),
                             Node{.kind = NodeKind::Mounted, .entry = i});
        if (f.kind == SourceKind::Database) recordItems_.emplace(f.path, leaf);
    }

    TreeView_Expand(tree_, root, TVE_EXPAND);
    ::SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(tree_, nullptr, TRUE);
}

// Resolves the template a record names, through templates.arc next to the
// database. Templates include one another, so this returns the merged set.
Template App::load_record_template(const std::vector<DbField>& fields)
{
    Template t;
    std::string ref;
    for (const DbField& f : fields) {
        if (f.name == "templateName" && !f.values.empty()) {
            ref = std::string(db_.string(f.values[0]));
            break;
        }
    }
    if (ref.empty()) return t;
    t.path = ref;

    if (!templates_.is_open()) {
        const fs::path p = db_.path().parent_path() / "templates.arc";
        if (!templates_.open(p)) {
            t.error = "templates.arc was not found next to the database";
            return t;
        }
    }

    return load_template(ref, [this](const std::string& want) -> std::vector<std::uint8_t> {
        for (const auto& e : templates_.entries()) {
            std::string n = e.name;
            for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
            if (n == want) return templates_.extract(e);
        }
        return {};
    });
}

void App::load(const std::wstring& path)
{
    // A folder means "mount everything under this", which is how a whole
    // install gets browsed as one tree.
    std::error_code dirEc;
    if (fs::is_directory(fs::path{path}, dirEc)) {
        load_folder(path);
        return;
    }
    mounted_ = false;

    // Sniff rather than trust the extension. An ARC announces itself; an ARZ
    // has no magic, so Database::open's own check -- that the tables meet end
    // to end and account for the file exactly -- decides. Anything else is
    // offered to the media player rather than failing with "not an archive".
    {
        std::ifstream probe(fs::path{path}, std::ios::binary);
        char magic[4]{};
        probe.read(magic, 4);
        if (probe.gcount() == 4 && std::memcmp(magic, "ARC", 3) != 0) {
            arc_.close();
            if (db_.open(fs::path{path})) {
                blob_.clear();
                blobName_.clear();
                set_view_mode(ViewMode::Text);
                rebuild_db_tree();
                set_status(0, narrow(fs::path{path}.filename().wstring()));
                set_status(1, std::format("{} records  |  {} strings",
                                          db_.records().size(), db_.strings().size()));
                set_status(2, "record database");
                ::SetWindowTextW(main_, (L"gd_arc_browser - " + path).c_str());
                return;
            }
            db_.close();
            load_loose_file(path);
            return;
        }
    }

    db_.close();
    if (!arc_.open(fs::path{path})) {
        const std::wstring msg = widen(std::format("Could not open archive:\n\n{}",
                                                   arc_.last_error()));
        ::MessageBoxW(main_, msg.c_str(), L"gd_arc_browser", MB_ICONERROR | MB_OK);
        set_status(0, "Load failed");
        return;
    }
    rebuild_tree();

    const auto& h = arc_.header();
    std::uint64_t raw = 0, packed = 0;
    for (const auto& e : arc_.entries()) { raw += e.decompressedSize; packed += e.compressedSize; }

    set_status(0, narrow(fs::path{path}.filename().wstring()));
    set_status(1, std::format("{} files  |  {} chunks", h.fileCount, h.chunkCount));
    set_status(2, std::format("{} packed -> {} raw ({:.2f}x)", human_size(packed),
                              human_size(raw), packed ? double(raw) / double(packed) : 0.0));

    std::wstring title = L"gd_arc_browser - " + path;
    ::SetWindowTextW(main_, title.c_str());
}

void App::rebuild_tree()
{
    ::SendMessageW(tree_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree_);
    nodes_.clear();
    recordItems_.clear();

    const auto& h = arc_.header();
    const std::size_t chunkTable = h.tocOffset;
    const std::size_t nameTable = chunkTable + h.chunkTableSize;
    const std::size_t entryTable = nameTable + h.nameTableSize;

    HTREEITEM root = add(nullptr,
        narrow(arc_.path().filename().wstring()),
        Node{.kind = NodeKind::Root, .offset = 0, .length = arc_.raw().size(),
             .detail = std::format(
                 "Archive : {}\nSize    : {} ({} bytes)\n\n"
                 "ARC version 3. Layout recovered from Engine.dll:\n"
                 "  0x000        2048 byte header\n"
                 "  0x800        payload (LZ4 chunks)\n"
                 "  0x{:X}  chunk table  ({} x 12 bytes)\n"
                 "  0x{:X}  name table   ({} bytes)\n"
                 "  0x{:X}  entry table  ({} x 44 bytes)\n",
                 narrow(arc_.path().wstring()), human_size(arc_.raw().size()),
                 arc_.raw().size(), chunkTable, h.chunkCount, nameTable, h.nameTableSize,
                 entryTable, h.fileCount)});

    // ---- header fields ----
    HTREEITEM hdr = add(root, "Header  (0x000 - 0x800)",
        Node{.kind = NodeKind::Group, .offset = 0, .length = kHeaderSize,
             .detail = "The engine reads 2048 bytes, requires the literal \"ARC\" and\n"
                       "version 3, then seeks to tocOffset.\n"
                       "Everything past offset 0x1C is zero padding."});

    struct Field { const char* name; std::size_t off; std::uint32_t val; const char* note; };
    const Field fields[]{
        {"magic",          0x00, h.magic,          "\"ARC\\0\""},
        {"version",        0x04, h.version,        "must be 3"},
        {"fileCount",      0x08, h.fileCount,      "entries in the entry table"},
        {"chunkCount",     0x0C, h.chunkCount,     "records in the chunk table"},
        {"chunkTableSize", 0x10, h.chunkTableSize, "bytes; always chunkCount * 12"},
        {"nameTableSize",  0x14, h.nameTableSize,  "bytes of NUL-joined paths"},
        {"tocOffset",      0x18, h.tocOffset,      "start of the three tables"},
    };
    for (const auto& f : fields) {
        std::string label = (f.off == 0)
            ? std::format("{:<15} = \"ARC\"        @0x{:02X}", f.name, f.off)
            : std::format("{:<15} = {:<11} @0x{:02X}", f.name, f.val, f.off);
        add(hdr, label,
            Node{.kind = NodeKind::HeaderField, .offset = f.off, .length = 4,
                 .detail = std::format("{}\n\noffset : 0x{:02X}\nsize   : 4 bytes\n"
                                       "value  : {} (0x{:X})\n\n{}",
                                       f.name, f.off, f.val, f.val, f.note)});
    }

    // ---- tables ----
    HTREEITEM tables = add(root, "Tables",
        Node{.kind = NodeKind::Group, .offset = chunkTable,
             .length = h.chunkTableSize + h.nameTableSize + h.fileCount * kEntryDiskSize,
             .detail = "The three TOC tables, stored back to back at tocOffset.\n"
                       "Their combined length lands exactly on EOF."});

    add(tables, std::format("Chunk table   {} x 12 B  @0x{:X}", h.chunkCount, chunkTable),
        Node{.kind = NodeKind::Table, .offset = chunkTable, .length = h.chunkTableSize,
             .detail = std::format(
                 "Chunk records, 12 bytes each:\n"
                 "  +0  uint32 offset             file offset of the LZ4 block\n"
                 "  +4  uint32 compressedSize\n"
                 "  +8  uint32 decompressedSize\n\n"
                 "{} records, {} bytes total.\n\n"
                 "A chunk whose two sizes are equal is stored uncompressed.",
                 h.chunkCount, h.chunkTableSize)});

    add(tables, std::format("Name table    {} B      @0x{:X}", h.nameTableSize, nameTable),
        Node{.kind = NodeKind::Table, .offset = nameTable, .length = h.nameTableSize,
             .detail = std::format(
                 "Flat blob of path strings. Entries index it with\n"
                 "nameOffset/nameLength rather than NUL scanning.\n\n"
                 "{} bytes.", h.nameTableSize)});

    add(tables, std::format("Entry table   {} x 44 B @0x{:X}", h.fileCount, entryTable),
        Node{.kind = NodeKind::Table, .offset = entryTable,
             .length = h.fileCount * kEntryDiskSize,
             .detail = std::format(
                 "File entries, 44 bytes on disk (64 in memory -- the engine\n"
                 "indexes them with <<6 and keeps pointers in the tail):\n"
                 "  +0x00 uint32 type              1 = stored, 3 = LZ4\n"
                 "  +0x04 uint32 offset\n"
                 "  +0x08 uint32 compressedSize\n"
                 "  +0x0C uint32 decompressedSize\n"
                 "  +0x10 uint32 crc\n"
                 "  +0x14 uint64 fileTime          Windows FILETIME\n"
                 "  +0x1C uint32 chunkCount\n"
                 "  +0x20 uint32 chunkIndex\n"
                 "  +0x24 uint32 nameLength\n"
                 "  +0x28 uint32 nameOffset\n\n"
                 "Bit 0 of type marks a live entry; the engine parks\n"
                 "bit-0-clear records on a free list.\n\n"
                 "{} entries, {} bytes total.",
                 h.fileCount, h.fileCount * kEntryDiskSize)});

    // ---- files, grouped by category then directory ----
    HTREEITEM files = add(root, std::format("Files  ({})", arc_.entries().size()),
        Node{.kind = NodeKind::Group,
             .detail = "Entries grouped by asset category, then by directory.\n"
                       "Categories follow the engine subsystems that load them."});

    std::map<Category, std::vector<const FileEntry*>> byCat;
    for (const auto& e : arc_.entries()) byCat[classify(e.name)].push_back(&e);

    for (auto& [cat, list] : byCat) {
        std::ranges::sort(list, [](auto* a, auto* b) { return a->name < b->name; });

        std::uint64_t raw = 0;
        for (auto* e : list) raw += e->decompressedSize;

        HTREEITEM catNode = add(files,
            std::format("{}  ({}, {})", category_name(cat), list.size(), human_size(raw)),
            Node{.kind = NodeKind::Category,
                 .detail = std::format("{} files, {} uncompressed.",
                                       list.size(), human_size(raw))});

        // Directory nodes are created lazily as paths are walked in sorted
        // order, so a shared prefix reuses the node already inserted.
        std::map<std::string, HTREEITEM> dirs;
        for (const FileEntry* e : list) {
            HTREEITEM parent = catNode;
            std::string acc;
            std::size_t start = 0;
            while (true) {
                const std::size_t slash = e->name.find_first_of("/\\", start);
                if (slash == std::string::npos) break;
                acc.assign(e->name, 0, slash);
                auto it = dirs.find(acc);
                if (it == dirs.end()) {
                    HTREEITEM d = add(parent, e->name.substr(start, slash - start),
                                      Node{.kind = NodeKind::Folder, .detail = acc});
                    it = dirs.emplace(acc, d).first;
                }
                parent = it->second;
                start = slash + 1;
            }
            add(parent, e->name.substr(start),
                Node{.kind = NodeKind::File,
                     .entry = static_cast<std::size_t>(e - arc_.entries().data()),
                     .detail = e->name});
        }
    }

    TreeView_Expand(tree_, root, TVE_EXPAND);
    TreeView_Expand(tree_, hdr, TVE_EXPAND);
    ::SendMessageW(tree_, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(tree_, nullptr, TRUE);
}

// Fills the References tab. Each row says which field named the asset and
// whether it can actually be opened, so a dead reference reads as one rather
// than as a preview that silently does nothing.
void App::set_references(std::vector<Reference> refs)
{
    refList_ = std::move(refs);
    ::SendMessageW(refs_, LB_RESETCONTENT, 0, 0);

    for (const Reference& r : refList_) {
        std::string line = std::format("{} {}{}", r.resolvable ? "*" : " ",
                                       r.field.empty() ? std::string{}
                                                       : r.field + " = ",
                                       r.path);
        if (!r.resolvable) line += "   (not found)";
        else if (r.record) line += "   (record)";
        const std::wstring w = widen(line);
        ::SendMessageW(refs_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    }

    TCITEMW ti{};
    ti.mask = TCIF_TEXT;
    std::wstring label = refList_.empty() ? L"References"
                                          : L"References (" +
                                                std::to_wstring(refList_.size()) + L")";
    ti.pszText = label.data();
    TabCtrl_SetItem(tabs_, int(Tab::References), &ti);
}

namespace {

// The extensions a record value can point at. A value only becomes a reference
// if it ends in one of these: record fields also hold bare words, numbers and
// display strings, and treating those as paths fills the list with noise.
bool reference_like(std::string_view v)
{
    static constexpr std::string_view kExt[]{".dbr", ".tex", ".msh", ".anm", ".wav", ".ogg",
                                             ".pfx", ".lua", ".qst", ".cnv", ".tpl", ".ssh",
                                             ".fnt", ".map", ".lvl", ".mif", ".txt"};
    if (v.size() < 5) return false;
    std::string low(v);
    for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (std::string_view e : kExt)
        if (low.ends_with(e)) return true;
    return false;
}

}  // namespace

// A record's own references: every string value that looks like an asset path.
// Records point at other records ("records/.../x.dbr"), at art ("items/.../
// x.tex", ".msh") and at sound, which is most of what a record is for.
void App::collect_record_refs(const std::vector<DbField>& fields, const Template*)
{
    std::vector<Reference> refs;
    for (const DbField& f : fields) {
        if (f.type != DbType::String) continue;
        for (std::uint32_t v : f.values) {
            const std::string_view s = db_.string(v);
            if (!reference_like(s)) continue;

            Reference r;
            r.field = f.name;
            r.path = std::string(s);
            r.record = r.path.size() >= 4 &&
                       canon(r.path).ends_with(".dbr");
            // Art lives in the archives, not the database, so a non-record
            // reference is the first thing that needs the whole install
            // mounted.
            r.resolvable = r.record ? recordItems_.contains(canon(r.path))
                                    : resolvable(r.path);
            refs.push_back(std::move(r));
        }
    }
    set_references(std::move(refs));
}

// Decides the viewer for an already-extracted payload and fills every tab.
// `metadata` is whatever the caller already knows about where it came from.
void App::present(const std::string& name, std::string metadata)
{
    const auto fmt = sniff_format(blob_);
    const Category cat = classify(name);
    std::vector<Reference> refs;

    metadata += std::format("detected    : {}\n",
                            !fmt.empty()           ? fmt
                            : is_map(blob_)        ? std::string_view{"Grim Dawn level map"}
                            : looks_textual(blob_) ? std::string_view{"plain text"}
                                                   : std::string_view{"(unrecognised binary)"});

    hexview_set_data(hex_, blob_, 0);
    set_content("");

    if (blob_.empty()) {
        set_view_mode(ViewMode::Text);
        metadata += "\n*** no payload: extraction produced nothing ***\n";
        set_content("(no data)");
    } else if (is_map(blob_)) {
        show_map(name, metadata, refs);
    } else if (cat == Category::Texture || (!fmt.empty() && fmt.starts_with("DirectDraw"))) {
        std::string err;
        const Image img = decode_texture(blob_, err);
        if (img.valid()) {
            set_view_mode(ViewMode::Image);
            imageview_set(image_, img,
                          std::format("{}   {}x{}  {}  mips={}{}", name, img.width, img.height,
                                      img.format, img.mipCount, img.hasAlpha ? "  alpha" : ""));
            metadata += std::format("\n---- texture ----\n{}  {}x{}  {} mips{}\n", img.format,
                                    img.width, img.height, img.mipCount,
                                    img.hasAlpha ? ", alpha" : "");
            set_status(2, std::format("{}  {}x{}  {}", img.format, img.width, img.height,
                                      human_size(blob_.size())));
        } else {
            set_view_mode(ViewMode::Text);
            metadata += std::format("\n*** texture decode failed: {} ***\n", err);
        }
    } else if (blob_.size() >= 4 && std::memcmp(blob_.data(), "QST2", 4) == 0) {
        // A quest is a graph, not a picture: the preview holds the structured
        // outline, Structure holds the header fields and the tiling checks,
        // and every record path and quest token it names goes to References.
        const Quest q = parse_qst(blob_);
        set_view_mode(ViewMode::Text);
        set_content(q.outline());
        metadata += "\n---- quest ----\n" + q.summary();
        for (const std::string& ref : q.references)
            refs.push_back(Reference{"quest ref", ref, canon(ref).ends_with(".dbr"),
                                     false});
        for (Reference& ref : refs)
            ref.resolvable = ref.record ? recordItems_.contains(canon(ref.path))
                                        : resolvable(ref.path);
        set_status(2, q.valid
            ? std::format("{} tasks, {} objectives, {} conditions/actions{}",
                          q.tasks.size(), q.objective_count(), q.record_count(),
                          q.tiled && q.locOffsetMatches ? "" : "  (does NOT tile)")
            : q.error);
    } else if (blob_.size() >= 4 && std::memcmp(blob_.data(), "ANM", 3) == 0) {
        // Tracks are bones and the names are 3ds Max Biped names, which are the
        // same names a .msh carries in section 8 -- so the skeleton listing is
        // also the binding between a clip and a model.
        const Animation an = parse_anm(blob_);
        set_view_mode(ViewMode::Text);
        set_content(an.outline());
        metadata += "\n---- animation ----\n" + an.summary();
        for (const AnmEvent& ev : an.events)
            for (const auto& [k, v] : ev.fields)
                if (k == "entity" && !v.empty())
                    refs.push_back(Reference{"anm entity", v, canon(v).ends_with(".dbr"),
                                             false});
        for (Reference& r : refs)
            r.resolvable = r.record ? recordItems_.contains(canon(r.path))
                                    : resolvable(r.path);
        set_status(2, an.valid
            ? std::format("{} tracks, {} frames at {} fps, {:.3f} s, {} events",
                          an.tracks.size(), an.frameCount, an.frameRate, an.duration(),
                          an.events.size())
            : an.error);
    } else if (is_pfx(blob_)) {
        // A .pfx has no magic of its own, so this branch is reached by the
        // same test sniff_format uses: version 101, a plausible name, and the
        // "PFX1" tag where the name ends. The preview is the emitter tree with
        // its property bags and a sparkline per curve; the texture and shader
        // each emitter names go to References so they open in place.
        const ParticleEffect fx = parse_pfx(blob_);
        set_view_mode(ViewMode::Text);
        set_content(fx.outline());
        metadata += "\n---- particle effect ----\n" + fx.summary();
        for (const std::string& ref : fx.references)
            refs.push_back(Reference{"pfx ref", ref, false, resolvable(ref)});
        set_status(2, fx.valid
            ? std::format("{} emitters, {} curves{}", fx.emitters.size(),
                          fx.curve_count(),
                          fx.tiled && fx.sizesMatch ? "" : "  (does NOT tile)")
            : fx.error);
    } else if (blob_.size() >= 4 && (std::memcmp(blob_.data(), "FNTX", 4) == 0 ||
                                     std::memcmp(blob_.data(), "FNTD", 4) == 0)) {
        // An FNTX carries its own glyph atlas, so the preview is that atlas in
        // the texture viewer -- zoom, alpha modes and the pixel readout all
        // apply, which is what makes it useful for checking a glyph. An FNTD
        // has no atlas: it wraps a TrueType file, so the preview is the
        // metadata instead. Either way Structure holds the full tables.
        const Font fnt = parse_fnt(blob_);
        metadata += "\n---- font ----\n" + fnt.summary() + "\n" + fnt.outline();
        if (fnt.kind == FontKind::Atlas && fnt.atlas.valid()) {
            set_view_mode(ViewMode::Image);
            imageview_set(image_, fnt.atlas,
                          std::format("{}   glyph atlas {}x{} {}   {} styles, {} glyphs",
                                      name, fnt.atlasWidth, fnt.atlasHeight,
                                      fnt_format_name(fnt.textureFormat),
                                      fnt.styles.size(), fnt.glyph_count()));
            set_status(2, std::format("{} styles, {} glyphs, {} kerning pairs, atlas {}x{}",
                                      fnt.styles.size(), fnt.glyph_count(),
                                      fnt.kerning_count(), fnt.atlasWidth,
                                      fnt.atlasHeight));
        } else {
            set_view_mode(ViewMode::Text);
            set_content(fnt.outline());
            set_status(2, fnt.valid
                ? (fnt.kind == FontKind::TrueType
                       ? std::format("wrapper around {}", fnt.payloadKind)
                       : std::format("atlas not decoded: {}", fnt.atlasError))
                : fnt.error);
        }
    } else if (blob_.size() >= 4 && std::memcmp(blob_.data(), "CNV ", 4) == 0) {
        // A conversation is a tree of dialogue steps with jumps. The preview
        // draws it as that tree with each step's text inlined; Structure holds
        // the header, the step kind census and the tiling checks; every quest
        // and record path it names goes to References.
        const Conversation c = parse_cnv(blob_);
        set_view_mode(ViewMode::Text);
        set_content(c.outline());
        metadata += "\n---- conversation ----\n" + c.summary();
        for (const std::string& ref : c.references)
            refs.push_back(Reference{"cnv ref", ref, canon(ref).ends_with(".dbr"), false});
        for (const std::string& snd : c.sounds)
            refs.push_back(Reference{"voice-over", snd, false, false});
        for (Reference& ref : refs)
            ref.resolvable = ref.record ? recordItems_.contains(canon(ref.path))
                                        : resolvable(ref.path);
        set_status(2, c.valid
            ? std::format("{} steps, {} languages{}", c.steps.size(), c.languages.size(),
                          c.tiled && c.locOffsetMatches ? "" : "  (does NOT tile)")
            : c.error);
    } else if (blob_.size() >= 4 && std::memcmp(blob_.data(), "SSH", 3) == 0) {
        // A shader collection has no picture to show, but it does have a
        // structure worth reading: its profiles, its parameter table, its
        // style names and every DXBC program with the constants bound to it.
        const ShaderPack pack = parse_ssh(blob_);
        set_view_mode(ViewMode::Text);
        metadata += "\n---- shader collection ----\n" +
                    (pack.valid ? pack.summary()
                                : std::format("*** {} ***\n", pack.error));
        set_content(pack.valid ? pack.summary() : pack.error);
        set_status(2, pack.valid ? std::format("{} programs, {} styles, {} parameters",
                                               pack.d3d11.size(), pack.styles.size(),
                                               pack.params.size())
                                 : pack.error);
    } else if (cat == Category::Mesh) {
        const Mesh m = parse_msh(blob_);
        if (m.valid) {
            set_view_mode(ViewMode::Mesh);
            // Meshes reference their shader and textures by archive path, so
            // give the viewer a resolver back into this archive.
            meshview_set(mesh_, m,
                         [this](const std::string& path) { return lookup(path); },
                         std::format("{}   {} verts  {} tris  {} materials", name,
                                     m.vertices.size(), m.indices.size() / 3,
                                     m.materials.size()));
            // What the viewer actually did with it -- which shader path, how
            // many submeshes, how many of their textures resolved -- belongs
            // next to what the parser found, not only in the status bar.
            metadata += "\n---- mesh ----\n" + m.summary() +
                        "\nviewer      : " + meshview_status(mesh_) + "\n";
            for (const Material& mat : m.materials) {
                if (!mat.shaderPath.empty())
                    refs.push_back(Reference{"shader", mat.shaderPath, false,
                                             resolvable(mat.shaderPath)});
                for (const MaterialParam& p : mat.params) {
                    if (p.text.empty() || !reference_like(p.text)) continue;
                    refs.push_back(Reference{p.name, p.text, false, resolvable(p.text)});
                }
            }
            set_status(2, meshview_status(mesh_));
        } else {
            set_view_mode(ViewMode::Text);
            metadata += std::format("\n*** mesh parse failed: {} ***\n", m.error);
        }
    } else if (cat == Category::Sound || (!fmt.empty() && fmt.starts_with("Ogg")) ||
               (!fmt.empty() && fmt.starts_with("RIFF"))) {
        // An .ogg can hold either a Vorbis soundtrack or Theora video, so the
        // container is opened before deciding which player to show.
        show_media(name, metadata);
    } else {
        set_view_mode(ViewMode::Text);
        if (looks_textual(blob_)) {
            constexpr std::size_t kMaxPreview = 256 * 1024;
            const std::size_t n2 = std::min(blob_.size(), kMaxPreview);
            std::string body(reinterpret_cast<const char*>(blob_.data()), n2);
            if (n2 < blob_.size())
                body += std::format("\n\n... truncated, {} more bytes (the Hex tab has all of it)",
                                    blob_.size() - n2);
            set_content(body);

            // Plain text assets name assets too -- .tpl includes, .lua requires,
            // the .txt tag files -- so scan for anything path shaped.
            std::string token;
            for (std::size_t i = 0; i <= body.size() && refs.size() < 500; ++i) {
                const char c = i < body.size() ? body[i] : '\0';
                if (c == '"' || c == '\r' || c == '\n' || c == '\t' || c == ',' || c == ';' ||
                    c == '=' || c == ' ' || c == '\0') {
                    if (reference_like(token))
                        refs.push_back(Reference{{}, token, canon(token).ends_with(".dbr"),
                                                 false});
                    token.clear();
                } else {
                    token += c;
                }
            }
            for (Reference& r : refs)
                r.resolvable = r.record ? recordItems_.contains(canon(r.path))
                                        : resolvable(r.path);
        } else {
            set_content("(binary payload -- see the Hex tab)");
        }
    }

    set_structure(metadata);
    set_references(std::move(refs));
    set_status(1, std::format("{} bytes", blob_.size()));
    blobName_ = name;
}

void App::on_select(HTREEITEM item)
{
    if (!item) return;
    TVITEMW ti{};
    ti.mask = TVIF_PARAM;
    ti.hItem = item;
    if (!TreeView_GetItem(tree_, &ti) || !ti.lParam) return;

    const Node& n = *reinterpret_cast<const Node*>(ti.lParam);

    if (n.kind == NodeKind::Record) {
        const DbRecord& r = db_.records()[n.entry];
        set_view_mode(ViewMode::Text);

        std::vector<DbField> fields;
        std::string err;
        const bool okFields = db_.read_fields(r, fields, err);

        // The record only carries names and values; its declared types, groups
        // and documentation come from the template it names.
        Template tpl = load_record_template(fields);
        const bool haveTpl = !tpl.path.empty();

        // The .dbr text is the record itself, so it belongs in Preview; the
        // annotated form, which carries each field's declared type and its
        // description from the template, is the Structure view of it.
        set_content(db_.to_dbr(r));
        set_structure(db_.dump(r, haveTpl ? &tpl : nullptr));

        // The hex view shows the decompressed record, not the packed bytes:
        // the packed form is an opaque LZ4 block with nothing to read in it,
        // where the payload is the field stream the docs describe.
        blob_.clear();
        if (okFields) {
            const std::size_t at = kArzHeaderSize + r.offset;
            const auto packed = db_.raw().subspan(at, r.compressedSize);
            std::vector<std::uint8_t> out(r.decompressedSize);
            if (lz4_decompress_block(packed, out) == r.decompressedSize) blob_ = std::move(out);
        }
        blobName_ = r.name;
        hexview_set_data(hex_, blob_, 0);
        collect_record_refs(fields, haveTpl ? &tpl : nullptr);
        set_status(1, std::format("{} fields  |  {} refs  |  {} bytes", fields.size(),
                                  refList_.size(), blob_.size()));
        set_status(2, r.className.empty() ? "(no class)" : r.className);
        return;
    }

    // A file in the mount: it may have come from any archive, any database or
    // from disk, so the metadata says which.
    if (n.kind == NodeKind::Mounted) {
        if (n.entry >= game_.files().size()) return;
        const MountedFile& f = game_.files()[n.entry];

        // A database record still gets the record treatment -- annotated
        // fields and its own references -- rather than being shown as text.
        if (const Database* db = game_.database(f); db && f.entry < db->records().size()) {
            const DbRecord& r = db->records()[f.entry];
            set_view_mode(ViewMode::Text);

            std::vector<DbField> fields;
            std::string err;
            (void)db->read_fields(r, fields, err);

            set_content(db->to_dbr(r));
            set_structure(std::format(
                "{}\n{}\n\nsource      : {}\nclass       : {}\nfields      : {}\n\n{}",
                f.path, std::string(std::min<std::size_t>(f.path.size(), 100), '-'),
                game_.source_name(f), r.className.empty() ? "(none)" : r.className,
                fields.size(), db->dump(r, nullptr)));

            const std::string dbr = db->to_dbr(r);
            blob_.assign(dbr.begin(), dbr.end());
            blobName_ = f.path;
            hexview_set_data(hex_, blob_, 0);

            std::vector<Reference> refs;
            for (const DbField& fl : fields) {
                if (fl.type != DbType::String) continue;
                for (std::uint32_t v : fl.values) {
                    const std::string_view s = db->string(v);
                    if (!reference_like(s)) continue;
                    Reference ref;
                    ref.field = fl.name;
                    ref.path = std::string(s);
                    ref.record = canon(ref.path).ends_with(".dbr");
                    ref.resolvable = game_.has(ref.path);
                    refs.push_back(std::move(ref));
                }
            }
            set_references(std::move(refs));
            set_status(1, std::format("{} fields  |  {} refs", fields.size(), refList_.size()));
            set_status(2, game_.source_name(f));
            return;
        }

        blob_ = game_.load(f);
        present(f.path, std::format(
            "{}\n{}\n\nsource      : {}\nkind        : {}\nsize        : {} ({} bytes)\n"
            "category    : {}\n",
            f.path, std::string(std::min<std::size_t>(f.path.size(), 100), '-'),
            game_.source_name(f),
            f.kind == SourceKind::Archive  ? "archive entry"
            : f.kind == SourceKind::Database ? "database record"
                                             : "loose file on disk",
            human_size(f.size), f.size, category_name(classify(f.path))));
        return;
    }

    // A folder in the mount summarises what is under it, across every source.
    if (n.kind == NodeKind::MountFolder) {
        const std::string prefix = n.detail + "/";
        std::size_t count = 0;
        std::uint64_t raw = 0;
        for (const MountedFile& f : game_.files())
            if (f.path.starts_with(prefix)) { ++count; raw += f.size; }

        blob_.clear();
        blobName_.clear();
        set_view_mode(ViewMode::Text);
        const std::string s = std::format("{}/\n\n{} files below this folder\ntotal : {}\n",
                                          n.detail, count, human_size(raw));
        set_structure(s);
        set_content(s);
        set_references({});
        hexview_set_data(hex_, {}, 0);
        set_status(1, std::format("{} files, {}", count, human_size(raw)));
        return;
    }

    if (n.kind == NodeKind::File) {
        const FileEntry& e = arc_.entries()[n.entry];
        blob_ = arc_.extract(e);

        std::string meta = std::format(
            "{}\n{}\n\n"
            "category    : {}\n"
            "entry index : {}\n"
            "type        : {} ({})\n"
            "offset      : 0x{:X}\n"
            "compressed  : {} ({} bytes)\n"
            "uncompressed: {} ({} bytes)\n"
            "ratio       : {:.2f}x\n"
            "chunks      : {} starting at index {}\n"
            "crc         : 0x{:08X}\n"
            "modified    : {}\n",
            e.name, std::string(std::min<std::size_t>(e.name.size(), 100), '-'),
            category_name(classify(e.name)), e.index,
            e.type, e.type == 3 ? "LZ4" : (e.type == 1 ? "stored" : "unknown"),
            e.offset, human_size(e.compressedSize), e.compressedSize,
            human_size(e.decompressedSize), e.decompressedSize, e.ratio(),
            e.chunkCount, e.chunkIndex, e.crc, format_filetime(e.fileTime()));

        if (blob_.empty() && e.decompressedSize)
            meta += "\n*** extraction failed: chunk data did not decode ***\n";

        present(e.name, std::move(meta));
        return;
    }

    // A folder groups entries rather than covering a byte range, so summarise
    // what sits underneath it instead of pointing at the file.
    if (n.kind == NodeKind::Folder) {
        const std::string prefix = n.detail + "/";
        std::size_t count = 0;
        std::uint64_t raw = 0, packed = 0;
        for (const auto& e : arc_.entries()) {
            if (e.name.starts_with(prefix)) {
                ++count;
                raw += e.decompressedSize;
                packed += e.compressedSize;
            }
        }
        blob_.clear();
        blobName_.clear();
        set_view_mode(ViewMode::Text);
        const std::string s = std::format(
            "{}/\n\n{} files below this folder\n"
            "packed       : {}\nuncompressed : {}\nratio        : {:.2f}x",
            n.detail, count, human_size(packed), human_size(raw),
            packed ? double(raw) / double(packed) : 0.0);
        set_structure(s);
        set_content(s);
        set_references({});
        hexview_set_data(hex_, {}, 0);
        set_status(1, std::format("{} files, {}", count, human_size(raw)));
        return;
    }

    // Structural node: show the archive itself and point at the byte range.
    blob_.clear();
    blobName_.clear();
    set_view_mode(ViewMode::Text);
    set_structure(n.detail);
    set_content(n.detail);
    set_references({});
    hexview_set_data(hex_, db_.is_open() ? db_.raw() : arc_.raw(), 0);
    if (n.length) {
        hexview_set_highlight(hex_, n.offset, n.length);
        hexview_goto(hex_, n.offset);
        set_status(1, std::format("0x{:X} .. 0x{:X}  ({} bytes)",
                                  n.offset, n.offset + n.length, n.length));
    } else {
        hexview_set_highlight(hex_, 0, 0);
        set_status(1, "");
    }
}

// Whether a reference can be opened, without opening it. The mounted index is
// a hash lookup; the fallbacks scan an archive's entry list. Neither
// decompresses anything, which matters because a mesh names several textures
// and the list is built every time the selection changes.
bool App::resolvable(const std::string& path)
{
    if (path.empty()) return false;

    mount_resources();
    if (game_.has(path)) return true;

    if (!arc_.is_open()) return false;
    if (find_entry(arc_, path)) return true;

    const std::string p = canon(path);
    const auto slash = p.find('/');
    if (slash == std::string::npos) return false;
    Archive* aux = aux_archive(path.substr(0, slash));
    return aux && find_entry(*aux, path.substr(slash + 1));
}

// Runs once, when asked. Matches a case- and separator-insensitive substring
// against the path, and narrows by asset category when one is chosen.
//
// What is searched is the namespace currently open: the whole mount when a
// folder is mounted, the entry table of a single archive, or the record paths
// of a database. Content search is deliberately not offered here rather than
// offered and quietly limited -- see docs/README.md.
void App::run_search()
{
    wchar_t buf[512]{};
    ::GetWindowTextW(search_, buf, 511);
    const std::string needle = canon(narrow(buf));

    const int sel = int(::SendMessageW(searchType_, CB_GETCURSEL, 0, 0));
    const bool anyType = (sel <= 0);
    const Category wantType = anyType ? Category::Count : Category(sel - 1);

    if (needle.empty() && anyType) { clear_search(); return; }

    hits_.clear();
    ::SendMessageW(results_, WM_SETREDRAW, FALSE, 0);
    ::SendMessageW(results_, LB_RESETCONTENT, 0, 0);

    constexpr std::size_t kMaxHits = 20000;
    auto consider = [&](const std::string& path, std::size_t index, bool mounted,
                        bool record) {
        if (hits_.size() >= kMaxHits) return;
        if (!anyType && classify(path) != wantType) return;
        if (!needle.empty() && canon(path).find(needle) == std::string::npos) return;
        hits_.push_back(SearchHit{path, index, mounted, record});
    };

    if (mounted_ && game_.ready()) {
        const auto& all = game_.files();
        for (std::size_t i = 0; i < all.size(); ++i)
            consider(all[i].path, i, true, all[i].kind == SourceKind::Database);
    } else if (arc_.is_open()) {
        const auto& e = arc_.entries();
        for (std::size_t i = 0; i < e.size(); ++i) consider(e[i].name, i, false, false);
    } else if (db_.is_open()) {
        const auto& r = db_.records();
        for (std::size_t i = 0; i < r.size(); ++i) consider(r[i].name, r[i].index, false, true);
    }

    for (const SearchHit& h : hits_) {
        const std::wstring w = widen(h.path);
        ::SendMessageW(results_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    }
    ::SendMessageW(results_, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(results_, nullptr, TRUE);

    searching_ = true;
    RECT rc{};
    ::GetClientRect(main_, &rc);
    layout();

    set_status(2, hits_.size() >= kMaxHits
        ? std::format("{} matches (capped)  |  Esc or Clear returns to the tree",
                      hits_.size())
        : std::format("{} matches  |  Esc or Clear returns to the tree", hits_.size()));
}

void App::clear_search()
{
    if (!searching_) return;
    searching_ = false;
    hits_.clear();
    ::SendMessageW(results_, LB_RESETCONTENT, 0, 0);
    layout();
    ::SetFocus(tree_);
}

void App::open_result(int index)
{
    if (index < 0 || std::size_t(index) >= hits_.size()) return;
    const SearchHit& h = hits_[std::size_t(index)];

    // A record jumps to its tree node so its fields and template show; an
    // archive entry is decoded straight into the preview.
    if (h.record && recordItems_.contains(canon(h.path))) {
        clear_search();
        HTREEITEM item = recordItems_[canon(h.path)];
        TreeView_SelectItem(tree_, item);
        TreeView_EnsureVisible(tree_, item);
        return;
    }

    blob_ = lookup(h.path);
    if (blob_.empty()) {
        set_status(2, std::format("{} could not be read", h.path));
        return;
    }
    present(h.path, std::format("{}\n{}\n\nsearch result\nsize        : {} bytes\n",
                                h.path, std::string(std::min<std::size_t>(h.path.size(), 100), '-'),
                                blob_.size()));
    set_tab(Tab::Preview);
}

void App::mount_resources()
{
    if (game_.ready()) return;
    const fs::path from = db_.is_open() ? db_.path() : arc_.path();
    if (from.empty()) return;
    set_status(2, "mounting game archives...");
    ::UpdateWindow(status_);
    game_.mount_from(from);
    set_status(2, game_.describe());
}

// Opens whatever a reference row names: a record is selected in the tree, an
// asset is decoded and previewed in place.
void App::follow_reference(int index)
{
    if (index < 0 || index >= int(refList_.size())) return;
    const Reference r = refList_[std::size_t(index)];

    if (r.record) {
        const auto it = recordItems_.find(canon(r.path));
        if (it == recordItems_.end()) {
            set_status(2, "that record is not in this database");
            return;
        }
        TreeView_SelectItem(tree_, it->second);
        TreeView_EnsureVisible(tree_, it->second);
        ::SetFocus(tree_);
        return;
    }

    mount_resources();
    std::vector<std::uint8_t> data = lookup(r.path);
    std::string source = "the open archive";
    if (data.empty()) {
        data = game_.load(r.path);
        source = game_.source_of(r.path);
    }
    if (data.empty()) {
        set_status(2, std::format("{} was not found in any mounted archive", r.path));
        return;
    }

    blob_ = std::move(data);
    present(r.path, std::format("{}\n{}\n\nfollowed from : {}\nfound in      : {}\n"
                                "size          : {} ({} bytes)\n",
                                r.path, std::string(std::min<std::size_t>(r.path.size(), 100), '-'),
                                blobName_.empty() ? std::string{"(selection)"} : blobName_,
                                source.empty() ? std::string{"(unknown)"} : source,
                                human_size(blob_.size()), blob_.size()));
    set_tab(Tab::Preview);
}

Archive* App::aux_archive(const std::string& name)
{
    const std::string key = canon(name);
    if (auto it = aux_.find(key); it != aux_.end()) return it->second.get();

    auto arc = std::make_unique<Archive>();
    const fs::path candidate = arc_.path().parent_path() / (name + ".arc");
    if (!arc->open(candidate)) {
        aux_.emplace(key, nullptr);          // remember the miss
        return nullptr;
    }
    Archive* raw = arc.get();
    aux_.emplace(key, std::move(arc));
    return raw;
}

std::vector<std::uint8_t> App::lookup(const std::string& path)
{
    if (path.empty()) return {};

    // Same archive first: a mesh usually sits beside the textures it names.
    if (arc_.is_open())
        if (const FileEntry* e = find_entry(arc_, path)) return arc_.extract(*e);

    // Then the whole install, mounted at the right points. This is what the
    // engine's file system does, and it is the only thing that finds a base
    // game texture named by an expansion mesh -- the leading-component guess
    // below would look for gdx1/resources/items.arc, which does not exist.
    mount_resources();
    if (auto bytes = game_.load(path); !bytes.empty()) return bytes;

    // Finally the old guess: the leading component names a sibling archive.
    // Kept for the case where a single archive was opened outside a game
    // install, where there is nothing to mount.
    if (!arc_.is_open()) return {};
    const std::string p = canon(path);
    const auto slash = p.find('/');
    if (slash == std::string::npos) return {};

    const std::string archiveName = path.substr(0, slash);
    const std::string rest = path.substr(slash + 1);
    Archive* aux = aux_archive(archiveName);
    if (!aux) return {};
    if (const FileEntry* e = find_entry(*aux, rest)) return aux->extract(*e);
    return {};
}

// Decides between the audio and the video player, loads whichever fits, and
// puts the metadata that would have filled the preview into the hex pane's
// neighbour instead -- the player owns the whole pane.
// A level map. Parsing scans the whole payload, and world001.map is 818 MB
// decompressed, so the status bar says what is happening first -- at roughly
// 400 MB/s the big one takes a couple of seconds and the window would
// otherwise look hung.
void App::show_map(const std::string& name, std::string& metadata,
                   std::vector<Reference>& refs)
{
    set_status(2, std::format("parsing {} of level map...", human_size(blob_.size())));
    ::UpdateWindow(status_);

    MapFile m = parse_map(blob_);
    metadata += "\n---- level map ----\n" + m.summary();

    // Everything a map places is a database record, so the references are the
    // union of the placement groups' name tables. Selecting one jumps to it
    // when a database is open.
    std::set<std::string> seen;
    for (const MapGroup& g : m.groups) {
        for (const std::string& rec : g.names) {
            if (refs.size() >= 4000) break;
            const std::string key = canon(rec);
            if (!seen.insert(key).second) continue;
            refs.push_back(Reference{{}, rec, true, recordItems_.contains(key)});
        }
    }

    const std::string caption =
        std::format("{}   {} placements in {} groups   {} minimaps", name, m.instanceCount,
                    m.groups.size(), m.images.size());
    set_view_mode(ViewMode::Map);
    mapview_set(map_, std::move(m), caption);
    set_status(2, mapview_status(map_));
    set_content("This is a level map; the Preview tab draws it.\r\n\r\n"
                "Tab switches between the placements and the region minimaps, [ and ] step\r\n"
                "through groups or minimaps, A overlays every group, F fits, the number keys\r\n"
                "toggle a placement kind, the wheel zooms and a drag pans.");
}

void App::show_media(const std::string& name, std::string metadata)
{
    set_view_mode(ViewMode::Media);

    // Theora and Vorbis both arrive as "OggS", so the container has to be
    // opened to tell a soundtrack from a video.
    const bool ogg = blob_.size() >= 4 && std::memcmp(blob_.data(), "OggS", 4) == 0;
    if (ogg) {
        std::string videoError;
        if (auto v = VideoStream::open(blob_, videoError)) {
            metadata += "\n---- video ----\n" + v->summary();
            mediaview_set_video(media_, std::move(v), name);
            set_structure(metadata);
            set_status(2, mediaview_status(media_));
            return;
        }
        // Not video: fall through and try it as a plain Vorbis soundtrack.
    }

    AudioClip clip = decode_audio(blob_);
    if (!clip.valid()) {
        mediaview_set_error(media_, name,
                            clip.error.empty() ? "this payload is not playable audio"
                                               : clip.error);
        set_structure(metadata + std::format("\n---- audio ----\n*** {} ***\n", clip.error));
        set_status(2, "not playable");
        return;
    }

    metadata += "\n---- audio ----\n" + clip.summary() +
                "\n\nSpace or F5 plays, F6 stops. Drag the bar to seek.\n";
    mediaview_set_audio(media_, std::move(clip), name);
    set_structure(metadata);
    set_status(2, mediaview_status(media_));
}

void App::play_current()
{
    if (mode_ != ViewMode::Media) {
        // Nothing playable is selected; the file can still be handed out.
        open_current_externally();
        return;
    }
    mediaview_toggle(media_);
    set_status(2, mediaview_status(media_));
}

void App::open_current_externally()
{
    if (blob_.empty()) {
        ::MessageBoxW(main_, L"Select a file first.", L"Open externally", MB_ICONINFORMATION);
        return;
    }
    std::string err;
    const std::wstring path =
        gdarc::open_externally(blob_, blobName_, err);
    if (path.empty()) {
        const std::wstring msg = widen(std::format("Could not hand the file to the "
                                                   "system player:\n\n{}", err));
        ::MessageBoxW(main_, msg.c_str(), L"Open externally", MB_ICONWARNING);
        return;
    }
    set_status(2, "handed to the system default player");
}

void App::extract_selected()
{
    HTREEITEM item = TreeView_GetSelection(tree_);
    if (!item) return;
    TVITEMW ti{};
    ti.mask = TVIF_PARAM;
    ti.hItem = item;
    if (!TreeView_GetItem(tree_, &ti) || !ti.lParam) return;

    const Node& n = *reinterpret_cast<const Node*>(ti.lParam);
    if (n.kind != NodeKind::File && n.kind != NodeKind::Record &&
        n.kind != NodeKind::Mounted) {
        ::MessageBoxW(main_, L"Select a file or record node first.", L"Extract",
                      MB_ICONINFORMATION);
        return;
    }

    // A database record is written back out as the .dbr text it was compiled
    // from, which is the form the editor and every modding tool expect.
    std::string sourceName;
    std::vector<std::uint8_t> data;
    if (n.kind == NodeKind::Mounted) {
        if (n.entry >= game_.files().size()) return;
        const MountedFile& f = game_.files()[n.entry];
        data = game_.load(f);
        sourceName = f.path;
        if (data.empty()) {
            ::MessageBoxW(main_, L"That file did not read back.", L"Extract", MB_ICONERROR);
            return;
        }
    } else if (n.kind == NodeKind::Record) {
        const DbRecord& r = db_.records()[n.entry];
        const std::string dbr = db_.to_dbr(r);
        if (dbr.empty()) {
            ::MessageBoxW(main_, L"That record did not decode.", L"Extract", MB_ICONERROR);
            return;
        }
        data.assign(dbr.begin(), dbr.end());
        sourceName = r.name;
    } else {
        const FileEntry& e = arc_.entries()[n.entry];
        data = arc_.extract(e);
        if (data.empty() && e.decompressedSize) {
            ::MessageBoxW(main_, L"Extraction failed.", L"Extract", MB_ICONERROR);
            return;
        }
        sourceName = e.name;
    }

    std::wstring leaf = widen(sourceName);
    if (const auto p = leaf.find_last_of(L"/\\"); p != std::wstring::npos)
        leaf = leaf.substr(p + 1);
    leaf.resize(std::min<std::size_t>(leaf.size(), MAX_PATH - 1));

    wchar_t buf[MAX_PATH]{};
    std::copy(leaf.begin(), leaf.end(), buf);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = main_;
    ofn.lpstrFilter = L"All files\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER;
    if (!::GetSaveFileNameW(&ofn)) return;

    HANDLE h = ::CreateFileW(buf, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        ::MessageBoxW(main_, L"Could not create the output file.", L"Extract", MB_ICONERROR);
        return;
    }
    DWORD wrote = 0;
    ::WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &wrote, nullptr);
    ::CloseHandle(h);
    set_status(2, std::format("wrote {} bytes", wrote));
}

void App::extract_all()
{
    if (!arc_.is_open()) return;

    wchar_t dir[MAX_PATH]{};
    BROWSEINFOW bi{};
    bi.hwndOwner = main_;
    bi.pszDisplayName = dir;
    bi.lpszTitle = L"Choose a destination folder for all archive contents";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;

    LPITEMIDLIST idl = ::SHBrowseForFolderW(&bi);
    if (!idl) return;
    wchar_t rootPath[MAX_PATH]{};
    const bool ok = ::SHGetPathFromIDListW(idl, rootPath);
    ::CoTaskMemFree(idl);
    if (!ok) return;

    const fs::path root{rootPath};
    std::size_t done = 0, failed = 0;
    std::uint64_t bytes = 0;

    for (const auto& e : arc_.entries()) {
        const auto data = arc_.extract(e);
        if (data.empty() && e.decompressedSize) { ++failed; continue; }

        fs::path out = root / fs::path{widen(e.name)};
        std::error_code ec;
        fs::create_directories(out.parent_path(), ec);

        HANDLE h = ::CreateFileW(out.wstring().c_str(), GENERIC_WRITE, 0, nullptr,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) { ++failed; continue; }
        DWORD wrote = 0;
        ::WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &wrote, nullptr);
        ::CloseHandle(h);
        ++done;
        bytes += wrote;

        if ((done % 64) == 0) {
            set_status(2, std::format("extracting... {}/{}", done, arc_.entries().size()));
            ::UpdateWindow(status_);
        }
    }

    set_status(2, std::format("extracted {} files ({}){}", done, human_size(bytes),
                              failed ? std::format(", {} failed", failed) : std::string{}));
    const std::wstring msg = widen(std::format("Extracted {} files ({}).{}", done,
                                               human_size(bytes),
                                               failed ? std::format("\n{} failed.", failed)
                                                      : std::string{}));
    ::MessageBoxW(main_, msg.c_str(), L"Extract all", MB_ICONINFORMATION | MB_OK);
}

LRESULT App::handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
        case WM_CREATE:
            build_children(hwnd);
            layout();
            return 0;

        case WM_SIZE:
            layout();
            return 0;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 700;
            mmi->ptMinTrackSize.y = 460;
            return 0;
        }

        case WM_SETCURSOR: {
            POINT pt{};
            ::GetCursorPos(&pt);
            ::ScreenToClient(hwnd, &pt);
            if (pt.x >= splitX_ && pt.x < splitX_ + kSplitterW) {
                ::SetCursor(::LoadCursorW(nullptr, IDC_SIZEWE));
                return TRUE;
            }
            break;
        }

        case WM_LBUTTONDOWN: {
            const int x = GET_X_LPARAM(lp);
            if (x >= splitX_ && x < splitX_ + kSplitterW) { dragX_ = true; ::SetCapture(hwnd); }
            return 0;
        }

        case WM_MOUSEMOVE:
            if (dragX_) { splitX_ = GET_X_LPARAM(lp); layout(); }
            return 0;

        case WM_LBUTTONUP:
            if (dragX_) { dragX_ = false; ::ReleaseCapture(); }
            return 0;

        case WM_NOTIFY: {
            auto* nm = reinterpret_cast<LPNMHDR>(lp);
            if (nm->idFrom == ID_TREE && nm->code == TVN_SELCHANGEDW) {
                on_select(reinterpret_cast<LPNMTREEVIEWW>(lp)->itemNew.hItem);
            } else if (nm->idFrom == ID_TABS && nm->code == TCN_SELCHANGE) {
                set_tab(Tab(TabCtrl_GetCurSel(tabs_)));
            }
            return 0;
        }

        case WM_COMMAND:
            if (LOWORD(wp) == ID_REFS && HIWORD(wp) == LBN_DBLCLK) {
                follow_reference(int(::SendMessageW(refs_, LB_GETCURSEL, 0, 0)));
                return 0;
            }
            if (LOWORD(wp) == ID_RESULTS &&
                (HIWORD(wp) == LBN_DBLCLK || HIWORD(wp) == LBN_SELCHANGE)) {
                open_result(int(::SendMessageW(results_, LB_GETCURSEL, 0, 0)));
                return 0;
            }
            if (LOWORD(wp) == ID_SEARCH_BTN && HIWORD(wp) == BN_CLICKED) {
                run_search();
                return 0;
            }
            switch (LOWORD(wp)) {
                case IDM_OPEN:        open_dialog(); return 0;
                case IDM_OPEN_FOLDER: open_folder_dialog(); return 0;
                case IDM_TAB_PREVIEW: set_tab(Tab::Preview); return 0;
                case IDM_TAB_STRUCT:  set_tab(Tab::Structure); return 0;
                case IDM_TAB_REFS:    set_tab(Tab::References); return 0;
                case IDM_TAB_HEX:     set_tab(Tab::Hex); return 0;
                case IDM_MOUNT:
                    mount_resources();
                    ::MessageBoxW(hwnd, widen(game_.describe()).c_str(), L"Game archives",
                                  MB_ICONINFORMATION | MB_OK);
                    return 0;
                case IDM_EXTRACT:     extract_selected(); return 0;
                case IDM_EXTRACT_ALL: extract_all(); return 0;
                case IDM_PLAY:        play_current(); return 0;
                case IDM_STOP:        mediaview_stop(media_); set_status(2, "stopped"); return 0;
                case IDM_OPEN_EXTERNAL: open_current_externally(); return 0;
                case IDM_GAME_SHADER: {
                    const bool nowForcing = !meshview_forcing_fallback(mesh_);
                    meshview_force_fallback(mesh_, nowForcing);
                    ::CheckMenuItem(::GetMenu(main_), IDM_GAME_SHADER,
                                    MF_BYCOMMAND | (nowForcing ? MF_UNCHECKED : MF_CHECKED));
                    on_select(TreeView_GetSelection(tree_));   // re-render
                    return 0;
                }
                case IDM_SEARCH_RUN:   run_search(); return 0;
                case IDM_SEARCH_CLEAR: clear_search(); return 0;
                case IDM_SEARCH_FOCUS:
                    ::SetFocus(search_);
                    ::SendMessageW(search_, EM_SETSEL, 0, -1);
                    return 0;

                case IDM_TEX_ZOOM_IN:  imageview_zoom_step(image_, +1); return 0;
                case IDM_TEX_ZOOM_OUT: imageview_zoom_step(image_, -1); return 0;
                case IDM_TEX_FIT:      imageview_fit(image_); return 0;
                case IDM_TEX_100:      imageview_set_zoom(image_, 1.0); return 0;
                case IDM_TEX_ROT_CW:   imageview_rotate_quadrant(image_, +1); return 0;
                case IDM_TEX_ROT_CCW:  imageview_rotate_quadrant(image_, -1); return 0;
                case IDM_TEX_ROT_180:  imageview_rotate_quadrant(image_, 2); return 0;
                case IDM_TEX_ROT_RESET: imageview_set_rotation(image_, 0.0); return 0;
                case IDM_TEX_RESET:    imageview_reset_view(image_); return 0;
                case IDM_TEX_RGBA:
                case IDM_TEX_RGB:
                case IDM_TEX_ALPHA: {
                    const ChannelMode m = LOWORD(wp) == IDM_TEX_RGBA ? ChannelMode::RGBA
                                        : LOWORD(wp) == IDM_TEX_RGB  ? ChannelMode::RGB
                                                                     : ChannelMode::AlphaOnly;
                    imageview_set_channel_mode(image_, m);
                    HMENU menu = ::GetMenu(main_);
                    ::CheckMenuRadioItem(menu, IDM_TEX_RGBA, IDM_TEX_ALPHA,
                                         LOWORD(wp), MF_BYCOMMAND);
                    return 0;
                }
                case IDM_TEX_CHECKER: {
                    const bool on = !imageview_checker(image_);
                    imageview_set_checker(image_, on);
                    ::CheckMenuItem(::GetMenu(main_), IDM_TEX_CHECKER,
                                    MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
                    return 0;
                }
                case IDM_TEX_INFO: {
                    const bool on = !imageview_info_visible(image_);
                    imageview_set_info_visible(image_, on);
                    ::CheckMenuItem(::GetMenu(main_), IDM_TEX_INFO,
                                    MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
                    return 0;
                }

                case IDM_EXIT:        ::DestroyWindow(hwnd); return 0;
                case IDM_ABOUT:
                    ::MessageBoxW(hwnd,
                        L"gd_arc_browser\n\n"
                        L"Browser for Grim Dawn .arc archives (ARC v3), .arz record\n"
                        L"databases and .map level maps, with viewers for textures,\n"
                        L"meshes, sound, video and level placements.\n\n"
                        L"Formats recovered from Engine.dll; every decoder here\n"
                        L"-- LZ4, DDS, MSH, SSH, RIFF, Ogg, Theora, MAP -- is a\n"
                        L"from-scratch implementation.\n\n"
                        L"C++20 / Win32.",
                        L"About", MB_ICONINFORMATION | MB_OK);
                    return 0;
                default: break;
            }
            return 0;

        case WM_DESTROY:
            if (uiFont_) ::DeleteObject(uiFont_);
            if (monoFont_) ::DeleteObject(monoFont_);
            ::PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK App::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return g_app ? g_app->handle(hwnd, msg, wp, lp) : ::DefWindowProcW(hwnd, msg, wp, lp);
}

// Enter runs the search, Escape clears it, and nothing else about the EDIT
// changes -- in particular no EN_CHANGE handler exists, so typing never
// triggers a search.
LRESULT CALLBACK search_edit_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    WNDPROC prev = g_app ? g_app->search_prev_proc() : nullptr;
    if (msg == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        if (g_app) ::PostMessageW(::GetParent(hwnd), WM_COMMAND, IDM_SEARCH_RUN, 0);
        return 0;
    }
    if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0;   // no beep
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        if (g_app) ::PostMessageW(::GetParent(hwnd), WM_COMMAND, IDM_SEARCH_CLEAR, 0);
        return 0;
    }
    return prev ? ::CallWindowProcW(prev, hwnd, msg, wp, lp)
                : ::DefWindowProcW(hwnd, msg, wp, lp);
}

bool App::create(int show, const std::wstring& openPath)
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &App::proc;
    wc.hInstance = inst_;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"GdArcBrowser";
    wc.hIcon = ::LoadIconW(nullptr, IDI_APPLICATION);
    if (!::RegisterClassExW(&wc)) return false;

    HMENU file = ::CreatePopupMenu();
    ::AppendMenuW(file, MF_STRING, IDM_OPEN, L"&Open archive, database or map...\tCtrl+O");
    ::AppendMenuW(file, MF_STRING, IDM_OPEN_FOLDER,
                  L"Open &folder or game install...\tCtrl+Shift+O");
    ::AppendMenuW(file, MF_STRING, IDM_MOUNT, L"&Mount alongside the open archive");
    ::AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(file, MF_STRING, IDM_SEARCH_FOCUS, L"&Search...\tCtrl+F");
    ::AppendMenuW(file, MF_STRING, IDM_SEARCH_CLEAR, L"Clear search\tEsc");
    ::AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(file, MF_STRING, IDM_EXTRACT, L"&Extract selected file...");
    ::AppendMenuW(file, MF_STRING, IDM_EXTRACT_ALL, L"Extract &all...");
    ::AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(file, MF_STRING, IDM_EXIT, L"E&xit");

    HMENU media = ::CreatePopupMenu();
    ::AppendMenuW(media, MF_STRING, IDM_PLAY, L"Play / &pause\tF5");
    ::AppendMenuW(media, MF_STRING, IDM_STOP, L"&Stop\tF6");
    ::AppendMenuW(media, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(media, MF_STRING, IDM_OPEN_EXTERNAL,
                  L"&Open in external player...\tF7");

    HMENU view = ::CreatePopupMenu();
    ::AppendMenuW(view, MF_STRING, IDM_TAB_PREVIEW, L"&Preview\tCtrl+1");
    ::AppendMenuW(view, MF_STRING, IDM_TAB_STRUCT, L"&Structure\tCtrl+2");
    ::AppendMenuW(view, MF_STRING, IDM_TAB_REFS, L"&References\tCtrl+3");
    ::AppendMenuW(view, MF_STRING, IDM_TAB_HEX, L"&Hex\tCtrl+4");
    ::AppendMenuW(view, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(view, MF_STRING | MF_UNCHECKED, IDM_GAME_SHADER,
                  L"Use &game shaders for meshes\tF8");

    HMENU tex = ::CreatePopupMenu();
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_ZOOM_IN, L"Zoom &in\tCtrl+=");
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_ZOOM_OUT, L"Zoom &out\tCtrl+-");
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_FIT, L"&Fit to window\tCtrl+0");
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_100,
                  L"&100%  (one texel = one pixel)\tCtrl+8");
    ::AppendMenuW(tex, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_ROT_CCW, L"Rotate 90\u00B0 &anticlockwise\tCtrl+[");
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_ROT_CW, L"Rotate 90\u00B0 &clockwise\tCtrl+]");
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_ROT_180, L"Rotate 1&80\u00B0");
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_ROT_RESET, L"Reset &rotation");
    ::AppendMenuW(tex, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(tex, MF_STRING | MF_CHECKED, IDM_TEX_RGBA, L"&RGBA");
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_RGB, L"RG&B  (ignore alpha)");
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_ALPHA, L"Alpha o&nly");
    ::AppendMenuW(tex, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(tex, MF_STRING | MF_CHECKED, IDM_TEX_CHECKER, L"Chec&kerboard");
    ::AppendMenuW(tex, MF_STRING | MF_CHECKED, IDM_TEX_INFO, L"Information &panel");
    ::AppendMenuW(tex, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(tex, MF_STRING, IDM_TEX_RESET, L"Reset &view");

    HMENU help = ::CreatePopupMenu();
    ::AppendMenuW(help, MF_STRING, IDM_ABOUT, L"&About");

    HMENU bar = ::CreateMenu();
    ::AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(file), L"&File");
    ::AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(media), L"&Media");
    ::AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(view), L"&View");
    ::AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(tex), L"&Texture");
    ::AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(help), L"&Help");

    HWND hwnd = ::CreateWindowExW(0, wc.lpszClassName, L"gd_arc_browser",
                                  WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                  1180, 760, nullptr, bar, inst_, nullptr);
    if (!hwnd) return false;

    ::ShowWindow(hwnd, show);
    ::UpdateWindow(hwnd);
    if (!openPath.empty()) load(openPath);
    return true;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR cmdLine, int show)
{
    ::SetProcessDPIAware();
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc{sizeof(icc),
                             ICC_TREEVIEW_CLASSES | ICC_BAR_CLASSES | ICC_TAB_CLASSES};
    ::InitCommonControlsEx(&icc);

    std::wstring openPath;
    if (cmdLine && *cmdLine) {
        openPath = cmdLine;
        if (openPath.front() == L'"' && openPath.size() > 1) {
            openPath.erase(0, 1);
            if (const auto q = openPath.find(L'"'); q != std::wstring::npos)
                openPath.erase(q);
        }
    }

    App app{inst};
    g_app = &app;
    if (!app.create(show, openPath)) {
        ::MessageBoxW(nullptr, L"Failed to create the main window.", L"gd_arc_browser",
                      MB_ICONERROR);
        return 1;
    }

    // Accelerators without a resource-script table.
    ACCEL accels[]{
        {FVIRTKEY | FCONTROL, 'O', IDM_OPEN},
        {FVIRTKEY | FCONTROL | FSHIFT, 'O', IDM_OPEN_FOLDER},
        {FVIRTKEY | FCONTROL, '1', IDM_TAB_PREVIEW},
        {FVIRTKEY | FCONTROL, '2', IDM_TAB_STRUCT},
        {FVIRTKEY | FCONTROL, '3', IDM_TAB_REFS},
        {FVIRTKEY | FCONTROL, '4', IDM_TAB_HEX},
        {FVIRTKEY, VK_F5, IDM_PLAY},
        {FVIRTKEY, VK_F6, IDM_STOP},
        {FVIRTKEY, VK_F7, IDM_OPEN_EXTERNAL},
        {FVIRTKEY, VK_F8, IDM_GAME_SHADER},
        {FVIRTKEY | FCONTROL, 'F', IDM_SEARCH_FOCUS},
        {FVIRTKEY, VK_ESCAPE, IDM_SEARCH_CLEAR},
        {FVIRTKEY | FCONTROL, '0', IDM_TEX_FIT},
        {FVIRTKEY | FCONTROL, '8', IDM_TEX_100},
        {FVIRTKEY | FCONTROL, VK_OEM_PLUS, IDM_TEX_ZOOM_IN},
        {FVIRTKEY | FCONTROL, VK_OEM_MINUS, IDM_TEX_ZOOM_OUT},
        {FVIRTKEY | FCONTROL, VK_OEM_4, IDM_TEX_ROT_CCW},
        {FVIRTKEY | FCONTROL, VK_OEM_6, IDM_TEX_ROT_CW},
    };
    HACCEL hacc = ::CreateAcceleratorTableW(accels, ARRAYSIZE(accels));

    MSG msg{};
    while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (hacc && ::TranslateAcceleratorW(::GetActiveWindow(), hacc, &msg)) continue;
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }

    if (hacc) ::DestroyAcceleratorTable(hacc);
    ::CoUninitialize();
    return static_cast<int>(msg.wParam);
}
