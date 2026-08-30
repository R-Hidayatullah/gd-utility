#include "shaderpack.hpp"

#include <algorithm>
#include <cstring>
#include <format>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;

u32 rd32(std::span<const u8> d, std::size_t off)
{
    if (off + 4 > d.size()) return 0;
    return u32(d[off]) | (u32(d[off + 1]) << 8) |
           (u32(d[off + 2]) << 16) | (u32(d[off + 3]) << 24);
}

std::string cstr(std::span<const u8> d, std::size_t off)
{
    if (off >= d.size()) return {};
    std::size_t e = off;
    while (e < d.size() && d[e]) ++e;
    return std::string(reinterpret_cast<const char*>(d.data() + off), e - off);
}

struct Chunk {
    std::string tag;
    std::size_t dataOff{0};
    u32 size{0};
};

std::vector<Chunk> dxbc_chunks(std::span<const u8> b)
{
    std::vector<Chunk> out;
    if (b.size() < 36) return out;
    const u32 n = rd32(b, 28);
    if (n == 0 || n > 32 || 32 + n * 4 > b.size()) return out;
    for (u32 i = 0; i < n; ++i) {
        const u32 o = rd32(b, 32 + i * 4);
        if (o + 8 > b.size()) continue;
        Chunk c;
        c.tag.assign(reinterpret_cast<const char*>(b.data() + o), 4);
        c.size = rd32(b, o + 4);
        c.dataOff = o + 8;
        if (c.dataOff + c.size <= b.size()) out.push_back(std::move(c));
    }
    return out;
}

void parse_rdef(std::span<const u8> b, std::size_t off, ShaderBlob& out)
{
    const auto d = b.subspan(off);
    // header: cbCount, cbOff, resCount, resOff, versionAndType, flags, creatorOff
    const u32 cbCount = rd32(d, 0);
    const u32 cbOff = rd32(d, 4);
    const u32 resCount = rd32(d, 8);
    const u32 resOff = rd32(d, 12);
    const u32 verType = rd32(d, 16);

    switch (verType >> 16) {
        case 0xFFFE: out.kind = ShaderKind::Vertex; break;
        case 0xFFFF: out.kind = ShaderKind::Pixel; break;
        case 0x4753: out.kind = ShaderKind::Geometry; break;
        case 0x4853: out.kind = ShaderKind::Hull; break;
        case 0x4453: out.kind = ShaderKind::Domain; break;
        case 0x4353: out.kind = ShaderKind::Compute; break;
        default: break;
    }
    out.major = int((verType >> 8) & 0xFF);
    out.minor = int(verType & 0xFF);

    for (u32 i = 0; i < cbCount && cbCount < 64; ++i) {
        const std::size_t rec = cbOff + std::size_t(i) * 24;
        if (rec + 24 > d.size()) break;
        CBufferInfo cb;
        cb.name = cstr(d, rd32(d, rec));
        const u32 varCount = rd32(d, rec + 4);
        const u32 varOff = rd32(d, rec + 8);
        cb.size = rd32(d, rec + 12);
        for (u32 v = 0; v < varCount && varCount < 1024; ++v) {
            const std::size_t vr = varOff + std::size_t(v) * 40;
            if (vr + 40 > d.size()) break;
            CBufferVar var;
            var.name = cstr(d, rd32(d, vr));
            var.offset = rd32(d, vr + 4);
            var.size = rd32(d, vr + 8);
            cb.vars.push_back(std::move(var));
        }
        out.cbuffers.push_back(std::move(cb));
    }

    for (u32 i = 0; i < resCount && resCount < 128; ++i) {
        const std::size_t rec = resOff + std::size_t(i) * 32;
        if (rec + 32 > d.size()) break;
        BoundResource r;
        r.name = cstr(d, rd32(d, rec));
        r.type = rd32(d, rec + 4);
        r.slot = rd32(d, rec + 20);
        out.resources.push_back(std::move(r));
    }
}

void parse_isgn(std::span<const u8> b, std::size_t off, ShaderBlob& out)
{
    const auto d = b.subspan(off);
    const u32 count = rd32(d, 0);
    for (u32 i = 0; i < count && count < 64; ++i) {
        const std::size_t rec = 8 + std::size_t(i) * 24;
        if (rec + 24 > d.size()) break;
        SignatureElement e;
        e.semantic = cstr(d, rd32(d, rec));
        e.index = rd32(d, rec + 4);
        e.componentType = rd32(d, rec + 12);
        e.reg = rd32(d, rec + 16);
        e.mask = rd32(d, rec + 20) & 0xFF;
        out.inputs.push_back(std::move(e));
    }
}


// Cursor-style readers for the DirectX11 records. They clamp rather than throw:
// a record that runs short is rejected by the tiling check afterwards, which is
// a better signal than a partial parse.
u32 rd_u32(std::span<const u8> d, std::size_t& o)
{
    if (o + 4 > d.size()) { o = d.size() + 1; return 0; }
    const u32 v = rd32(d, o);
    o += 4;
    return v;
}

bool rd_string(std::span<const u8> d, std::size_t& o, std::string& out)
{
    const u32 n = rd_u32(d, o);
    if (n > 0x100000 || o + n > d.size()) { o = d.size() + 1; return false; }
    out.assign(reinterpret_cast<const char*>(d.data() + o), n);
    o += n;
    return true;
}

// The loader folds three type codes onto others as it reads.
u32 remap_type(u32 t)
{
    switch (t) {
        case 12: return 9;
        case 13: return 11;
        case 7:  return 15;
        default: return t;
    }
}

}  // namespace

const CBufferVar* CBufferInfo::find(std::string_view n) const
{
    for (const auto& v : vars)
        if (v.name == n) return &v;
    return nullptr;
}

// Only codes 7..10 are established, from the .msh material parameters, which
// use the same enum. Anything else is reported as its number rather than
// guessed at: the sizes in the bind records say how wide a value is, so a
// wrong name here would add nothing and could mislead.
std::string param_type_name(std::uint32_t t)
{
    switch (t) {
        case 7:  return "string";
        case 8:  return "float2";
        case 9:  return "float3";
        case 10: return "float";
        default: return std::format("type {}", t);
    }
}

const char* kind_name(ShaderKind k) noexcept
{
    switch (k) {
        case ShaderKind::Vertex:   return "vs";
        case ShaderKind::Pixel:    return "ps";
        case ShaderKind::Geometry: return "gs";
        case ShaderKind::Hull:     return "hs";
        case ShaderKind::Domain:   return "ds";
        case ShaderKind::Compute:  return "cs";
        default:                   return "??";
    }
}

bool reflect_dxbc(std::span<const u8> blob, ShaderBlob& out)
{
    out.bytecode = blob;
    if (blob.size() < 32 || std::memcmp(blob.data(), "DXBC", 4) != 0) return false;
    out.container = true;
    for (const Chunk& c : dxbc_chunks(blob)) {
        if (c.tag == "RDEF") parse_rdef(blob, c.dataOff, out);
        else if (c.tag == "ISGN") parse_isgn(blob, c.dataOff, out);
    }
    return out.kind != ShaderKind::Unknown;
}

const ShaderBlob* ShaderPack::first(ShaderKind k) const
{
    for (const auto& b : d3d11)
        if (b.kind == k) return &b;
    return nullptr;
}

// The programs come out in block order, and a pass is a vertex program
// followed by its pixel program, so the first such adjacent pair is the main
// pass. Taking the first vertex and the first pixel program independently --
// which is what this used to do -- can pair shaders from different passes.
bool ShaderPack::main_pass(std::size_t& vs, std::size_t& ps) const
{
    for (std::size_t i = 0; i + 1 < programs.size(); ++i) {
        if (programs[i].stage != 5 || programs[i + 1].stage != 6) continue;
        if (d3d11[programs[i].blob].kind != ShaderKind::Vertex) continue;
        if (d3d11[programs[i + 1].blob].kind != ShaderKind::Pixel) continue;
        vs = i;
        ps = i + 1;
        return true;
    }
    return false;
}


std::size_t ShaderPack::find_style(std::string_view name) const
{
    for (std::size_t i = 0; i < styles.size(); ++i)
        if (styles[i].name == name) return i;
    return static_cast<std::size_t>(-1);
}

bool ShaderPack::style_programs(std::size_t style, std::size_t pass, std::size_t& vsBlob,
                                std::size_t& psBlob) const
{
    if (style >= styles.size()) return false;
    const ShaderStyle& st = styles[style];
    if (pass >= st.passes.size()) return false;

    bool haveVs = false, havePs = false;
    for (const ShaderPassState& v : st.passes[pass].states) {
        if (v.kind != 1 && v.kind != 2) continue;

        // Either straight into the pool, or through a parameter whose default
        // is a pool index. The loader clears a parameter's runtime value as it
        // reads, so in a freshly loaded shader it is always the latter.
        std::size_t poolIndex = static_cast<std::size_t>(-1);
        if (v.fromPool) {
            poolIndex = v.index;
        } else if (v.index < params.size() && params[v.index].hasDefault) {
            poolIndex = params[v.index].poolIndex;
        }
        if (poolIndex >= pool.size()) continue;

        const ShaderPoolEntry& e = pool[poolIndex];
        if (!e.is_program() || e.program >= programs.size()) continue;
        const std::size_t blob = programs[e.program].blob;
        if (blob >= d3d11.size()) continue;

        if (v.kind == 1 && e.type == 5) { vsBlob = blob; haveVs = true; }
        else if (v.kind == 2 && e.type == 6) { psBlob = blob; havePs = true; }
    }
    return haveVs || havePs;
}

std::size_t ShaderPack::preferred_style() const
{
    if (styles.empty()) return static_cast<std::size_t>(-1);
    // The names the engine uses for an ordinary lit pass, most direct first.
    // Anything else and the model renders as a shadow map or a depth prepass,
    // which looks like a bug rather than a shader.
    static constexpr const char* kWanted[]{
        "dLightDiffuseAmbientStyle", "ambientLightStyle", "dLightDiffuseStyle",
        "pLightDiffuseStyle", "pLightSimpleStyle", "normal", "deferred",
    };
    for (const char* w : kWanted) {
        const std::size_t i = find_style(w);
        if (i != static_cast<std::size_t>(-1)) {
            std::size_t vs = 0, ps = 0;
            if (style_programs(i, 0, vs, ps)) return i;
        }
    }
    for (std::size_t i = 0; i < styles.size(); ++i) {
        std::size_t vs = 0, ps = 0;
        if (style_programs(i, 0, vs, ps)) return i;
    }
    return 0;
}

std::string ShaderPack::summary() const
{
    std::string s;
    s += "profiles:\n";
    for (const auto& p : profiles)
        s += std::format("   {:<12} {} bytes @0x{:X}\n", p.name, p.block.size(), p.offset);

    if (d3d11.empty()) {
        s += "\nno DirectX11 profile in this shader\n";
        return s;
    }
    if (!styles.empty()) {
        s += std::format("\nstyles ({}):\n", styles.size());
        for (std::size_t i = 0; i < styles.size(); ++i) {
            const ShaderStyle& st = styles[i];
            s += std::format("   [{}] {}   sort {}   {} pass{}\n", i, st.name,
                             st.sortOrder, st.passes.size(),
                             st.passes.size() == 1 ? "" : "es");
            for (std::size_t pi = 0; pi < st.passes.size(); ++pi) {
                std::size_t vs = 0, ps = 0;
                const bool got = style_programs(i, pi, vs, ps);
                s += std::format("        pass {}: {} states", pi,
                                 st.passes[pi].states.size());
                if (got)
                    s += std::format("   vs blob {}, ps blob {}", vs, ps);
                else
                    s += "   (no program states)";
                s += "\n";
            }
        }
    }
    if (!pool.empty()) {
        std::size_t progs = 0, textures = 0;
        for (const ShaderPoolEntry& e : pool) {
            if (e.is_program()) ++progs;
            else if (e.type == 15) ++textures;
        }
        s += std::format("\nconstant pool: {} entries -- {} programs, {} textures\n",
                         pool.size(), progs, textures);
        for (const ShaderPoolEntry& e : pool)
            if (e.type == 15 && !e.name.empty()) s += "   texture " + e.name + "\n";
    }
    if (!params.empty()) {
        s += std::format("\nparameters ({}):\n", params.size());
        for (std::size_t i = 0; i < params.size(); ++i) {
            const ShaderParam& p = params[i];
            s += std::format("   [{:>2}] {:<28} {}\n", i, p.name, param_type_name(p.type));
        }
    }

    s += std::format("\nDirectX11 shaders: {} ({} declared)\n", d3d11.size(), declaredPrograms);
    for (std::size_t i = 0; i < d3d11.size(); ++i) {
        const ShaderBlob& b = d3d11[i];
        s += std::format("   [{}] {}_{}_{}  {} bytes  {} cbuffers  {} resources\n",
                         i, kind_name(b.kind), b.major, b.minor,
                         b.bytecode.size(), b.cbuffers.size(), b.resources.size());
        if (i < programs.size() && !programs[i].binds.empty()) {
            s += std::format("        {} constant bindings\n", programs[i].binds.size());
            for (const ShaderBind& bd : programs[i].binds)
                s += std::format("          {:<28} +{} {} bytes\n",
                                 bd.param < params.size() ? params[bd.param].name
                                                          : std::format("#{}", bd.param),
                                 bd.offset, bd.size);
        }
        for (const auto& e : b.inputs)
            s += std::format("        in  {}{}  reg{}\n", e.semantic, e.index, e.reg);
        for (const auto& r : b.resources)
            s += std::format("        res {} slot {}\n", r.name, r.slot);
    }
    return s;
}

ShaderPack parse_ssh(std::span<const u8> data)
{
    ShaderPack pack;
    if (data.size() < 8 || std::memcmp(data.data(), "SSH", 3) != 0) {
        pack.error = "not a SSH shader collection";
        return pack;
    }
    if (data[3] != 4) {
        pack.error = std::format("unsupported SSH version {}", int(data[3]));
        return pack;
    }

    std::size_t off = 4;
    while (off + 4 <= data.size()) {
        const u32 nameLen = rd32(data, off);
        if (nameLen == 0 || nameLen > 256 || off + 4 + nameLen + 4 > data.size()) break;
        ShaderProfile p;
        p.name.assign(reinterpret_cast<const char*>(data.data() + off + 4), nameLen);
        off += 4 + nameLen;

        const u32 blockSize = rd32(data, off);
        off += 4;
        if (blockSize > data.size() - off) break;
        p.offset = off;
        p.block = data.subspan(off, blockSize);
        off += blockSize;
        pack.profiles.push_back(std::move(p));
    }

    if (pack.profiles.empty()) {
        pack.error = "no profile blocks";
        return pack;
    }

    const auto it = std::ranges::find_if(pack.profiles,
                                         [](const ShaderProfile& p) { return p.name == "DirectX11"; });
    if (it == pack.profiles.end()) {
        pack.error = "no DirectX11 profile";
        pack.valid = true;                 // profile list is still useful
        return pack;
    }

    // The block is three length-prefixed records that tile it exactly. That
    // they tile at all is the check: a wrong reading overruns or leaves a
    // remainder, and neither happens in any of the 271 shipped shaders.
    const auto blk = it->block;
    std::span<const u8> tag0, tag1, tag2;
    {
        std::size_t o = 0;
        bool tiled = true;
        while (o + 8 <= blk.size()) {
            const u32 tag = rd32(blk, o);
            const u32 size = rd32(blk, o + 4);
            if (size > blk.size() - o - 8) { tiled = false; break; }
            const auto body = blk.subspan(o + 8, size);
            if (tag == 0) tag0 = body;
            else if (tag == 1) tag1 = body;
            else if (tag == 2) tag2 = body;
            o += 8 + size;
        }
        if (!tiled || o != blk.size()) { tag0 = tag1 = tag2 = {}; }
    }

    // ---- tag 0: the parameter table ----
    //
    // The record's last two fields are a "has default" flag and a **pool
    // index**, not two more float defaults. That matters: the loader clears the
    // parameter's runtime value slot as it reads, so every pass bind resolves
    // through this index -- it is what makes a style's programs findable.
    if (!tag0.empty()) {
        const u32 count = rd32(tag0, 0);
        std::size_t o = 4;
        for (u32 i = 0; i < count; ++i) {
            if (o + 4 > tag0.size()) break;
            const u32 len = rd32(tag0, o);
            o += 4;
            if (len > 200 || o + len + 24 > tag0.size()) break;
            ShaderParam p;
            p.name.assign(reinterpret_cast<const char*>(tag0.data() + o), len);
            o += len;
            p.type = remap_type(rd32(tag0, o));
            p.count = rd32(tag0, o + 4);
            // Two words the loader steps over without reading.
            p.hasDefault = rd32(tag0, o + 16) != 0;
            p.poolIndex = p.hasDefault ? rd32(tag0, o + 20) : 0xFFFFFFFFu;
            o += 24;
            pack.params.push_back(std::move(p));
        }
    }

    // ---- tag 2: the style table ----
    if (!tag2.empty()) {
        std::size_t o = 0;
        const u32 count = rd_u32(tag2, o);
        bool ok = count <= 1000;
        for (u32 i = 0; ok && i < count; ++i) {
            ShaderStyle st;
            if (!rd_string(tag2, o, st.name)) { ok = false; break; }
            st.sortOrder = std::int32_t(rd_u32(tag2, o));
            const u32 passes = rd_u32(tag2, o);
            if (passes > 4096 || o > tag2.size()) { ok = false; break; }
            for (u32 pi = 0; ok && pi < passes; ++pi) {
                ShaderPass ps;
                const u32 states = rd_u32(tag2, o);
                if (states > 4096 || o + std::size_t(states) * 16 > tag2.size()) {
                    ok = false;
                    break;
                }
                ps.states.reserve(states);
                for (u32 k = 0; k < states; ++k) {
                    ShaderPassState v;
                    v.kind = rd_u32(tag2, o);
                    v.slot = rd_u32(tag2, o);
                    v.fromPool = rd_u32(tag2, o);
                    v.index = rd_u32(tag2, o);
                    ps.states.push_back(v);
                }
                st.passes.push_back(std::move(ps));
            }
            if (ok) pack.styles.push_back(std::move(st));
        }
        // The table has to consume its record exactly. It does in all 271
        // shipped shaders; anything else means the reading is wrong, so drop
        // it rather than present a half-parsed style list.
        if (!ok || o != tag2.size()) pack.styles.clear();
    }

    // ---- tag 1: the constant and resource pool ----
    //
    // Not a bare list of programs: nine types share it, and the programs are
    // two of them. Walking it by type is what lets the style table's indices
    // mean anything.
    if (!tag1.empty()) {
        std::size_t o = 0;
        const u32 count = rd_u32(tag1, o);
        pack.declaredPrograms = count;
        bool ok = count <= 1000;
        for (u32 i = 0; ok && i < count; ++i) {
            ShaderPoolEntry e;
            e.type = remap_type(rd_u32(tag1, o));
            switch (e.type) {
                case 0: case 1: case 10:
                    e.words[0] = rd_u32(tag1, o);
                    break;
                case 8:
                    for (int k = 0; k < 2; ++k) e.words[k] = rd_u32(tag1, o);
                    break;
                case 9:
                    for (int k = 0; k < 3; ++k) e.words[k] = rd_u32(tag1, o);
                    break;
                case 11:
                    for (int k = 0; k < 4; ++k) e.words[k] = rd_u32(tag1, o);
                    break;
                case 2: case 15:
                    if (!rd_string(tag1, o, e.name)) ok = false;
                    break;
                case 5: case 6: {
                    ShaderProgram prog;
                    prog.stage = e.type;
                    const u32 binds = rd_u32(tag1, o);
                    if (binds > 4096 || o + std::size_t(binds) * 20 > tag1.size()) {
                        ok = false;
                        break;
                    }
                    prog.binds.reserve(binds);
                    for (u32 b = 0; b < binds; ++b) {
                        ShaderBind bd;
                        bd.kind = rd_u32(tag1, o);
                        bd.offset = rd_u32(tag1, o);
                        bd.size = rd_u32(tag1, o);
                        bd.flags = rd_u32(tag1, o);
                        bd.param = rd_u32(tag1, o);
                        prog.binds.push_back(bd);
                    }
                    const u32 size = rd_u32(tag1, o);
                    if (size < 32 || o + size > tag1.size()) { ok = false; break; }
                    ShaderBlob sb;
                    // Reflection can come back short -- a blob with no RDEF
                    // chunk, or a payload that is not DXBC at all. Neither is
                    // a reason to reject the whole pool and with it the style
                    // table: the pool already states the stage, and a program
                    // the viewer cannot bind is worth reporting rather than
                    // losing. Eight shipped shaders need this.
                    (void)reflect_dxbc(tag1.subspan(o, size), sb);
                    if (sb.kind == ShaderKind::Unknown)
                        sb.kind = (e.type == 5) ? ShaderKind::Vertex : ShaderKind::Pixel;
                    o += size;
                    prog.blob = pack.d3d11.size();
                    e.program = pack.programs.size();
                    pack.d3d11.push_back(std::move(sb));
                    pack.programs.push_back(std::move(prog));
                    break;
                }
                default:
                    ok = false;
                    break;
            }
            if (!ok) break;
            pack.pool.push_back(std::move(e));
        }
        if (!ok || o != tag1.size()) {
            // Same rule as the style table: a partial walk is worse than none,
            // because the style indices would point at the wrong entries.
            pack.error = std::format(
                "pool walk stopped after {} of {} entries at 0x{:X} of 0x{:X}",
                pack.pool.size(), count, o, tag1.size());
            pack.pool.clear();
            pack.styles.clear();
        } else {
            pack.blockTiled = true;
        }
    }

    // The program signature does not find every container -- a shader whose
    // pass framing differs still holds usable DXBC -- so sweep for any
    // container the scan above did not claim and keep it as a plain blob. This
    // is the behaviour the viewer had before programs were decoded, kept as a
    // floor so nothing is lost.
    const auto scan = tag1.empty() ? blk : tag1;
    if (pack.d3d11.empty()) {
        std::vector<std::pair<std::size_t, std::size_t>> claimed;
        claimed.reserve(pack.d3d11.size());
        for (const ShaderBlob& b : pack.d3d11) {
            const std::size_t at = std::size_t(b.bytecode.data() - scan.data());
            claimed.emplace_back(at, at + b.bytecode.size());
        }
        auto is_claimed = [&](std::size_t at) {
            for (const auto& [lo, hi] : claimed)
                if (at >= lo && at < hi) return true;
            return false;
        };

        for (std::size_t i = 0; i + 32 <= scan.size();) {
            if (std::memcmp(scan.data() + i, "DXBC", 4) != 0) { ++i; continue; }
            const u32 ver = rd32(scan, i + 20);
            const u32 total = rd32(scan, i + 24);
            const u32 chunks = rd32(scan, i + 28);
            if (ver != 1 || total < 32 || total > scan.size() - i || chunks == 0 || chunks > 32) {
                ++i;
                continue;
            }
            if (!is_claimed(i)) {
                ShaderBlob sb;
                if (reflect_dxbc(scan.subspan(i, total), sb)) pack.d3d11.push_back(std::move(sb));
            }
            i += total;
        }
    }

    pack.valid = true;
    return pack;
}

}  // namespace gdarc
