#include "tpl.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <set>

namespace gdarc {
namespace {

std::string trim(std::string_view s)
{
    std::size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string_view::npos) return {};
    std::size_t e = s.find_last_not_of(" \t\r\n");
    return std::string(s.substr(b, e - b + 1));
}

// Values are quoted; a few defaults contain no quotes at all, so fall back to
// the trimmed remainder rather than dropping the line.
std::string unquote(std::string_view s)
{
    const std::size_t q1 = s.find('"');
    const std::size_t q2 = s.rfind('"');
    if (q1 != std::string_view::npos && q2 > q1) return std::string(s.substr(q1 + 1, q2 - q1 - 1));
    return trim(s);
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

const TemplateVar* Template::find(const std::string& name) const
{
    const auto it = vars.find(name);
    return it == vars.end() ? nullptr : &it->second;
}

std::string normalise_template_path(std::string ref)
{
    for (char& c : ref) if (c == '\\') c = '/';
    std::string low = lower(ref);
    constexpr std::string_view kPrefix = "database/templates/";
    if (low.starts_with(kPrefix)) ref = ref.substr(kPrefix.size());
    return lower(ref);
}

Template parse_tpl(std::span<const std::uint8_t> text)
{
    Template t;
    const std::string_view s(reinterpret_cast<const char*>(text.data()), text.size());

    // Block stack: the parser only needs to know whether it is inside a
    // Variable and which Group it sits in, so a name stack is enough.
    std::vector<std::string> stack;
    std::string groupName;
    std::vector<std::string> groupStack;
    TemplateVar cur;
    bool inVar = false;
    std::string pending;                    // block keyword seen, awaiting '{'

    std::size_t p = 0;
    while (p <= s.size()) {
        const std::size_t nl = std::min(s.find('\n', p), s.size());
        const std::string line = trim(s.substr(p, nl - p));
        p = nl + 1;
        if (line.empty()) { if (nl >= s.size()) break; continue; }

        if (line == "Group" || line == "Variable") { pending = line; continue; }

        if (line == "{") {
            stack.push_back(pending);
            if (pending == "Variable") { inVar = true; cur = TemplateVar{}; cur.group = groupName; }
            else if (pending == "Group") { groupStack.push_back(groupName); }
            pending.clear();
            continue;
        }

        if (line == "}") {
            if (stack.empty()) { t.error = "unbalanced closing brace"; return t; }
            const std::string kind = stack.back();
            stack.pop_back();
            if (kind == "Variable") {
                inVar = false;
                if (cur.name.empty()) { t.error = "a Variable block declares no name"; return t; }
                if (lower(cur.type) == "include") {
                    if (!cur.defaultValue.empty()) t.includes.push_back(cur.defaultValue);
                } else {
                    t.vars.emplace(cur.name, cur);
                }
            } else if (kind == "Group") {
                groupName = groupStack.empty() ? std::string{} : groupStack.back();
                if (!groupStack.empty()) groupStack.pop_back();
            }
            continue;
        }

        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(std::string_view(line).substr(0, eq));
        const std::string val = unquote(std::string_view(line).substr(eq + 1));

        if (inVar) {
            if (key == "name") cur.name = val;
            else if (key == "type") cur.type = val;
            else if (key == "class") cur.cls = val;
            else if (key == "description") cur.description = val;
            else if (key == "defaultValue") cur.defaultValue = val;
        } else if (key == "name") {
            groupName = val;
        }

        if (nl >= s.size()) break;
    }

    if (!stack.empty()) { t.error = "unbalanced braces"; return t; }
    t.valid = true;
    return t;
}

Template load_template(const std::string& path, const TemplateResolver& resolve, int maxDepth)
{
    Template out;
    out.path = path;
    if (!resolve) { out.error = "no template resolver"; return out; }

    std::set<std::string> seen;
    // Breadth first from the named template, so an outer declaration is added
    // before the included one and wins the emplace.
    std::vector<std::pair<std::string, int>> queue{{normalise_template_path(path), 0}};

    while (!queue.empty()) {
        const auto [p, depth] = queue.front();
        queue.erase(queue.begin());
        if (depth > maxDepth || !seen.insert(p).second) continue;

        const auto bytes = resolve(p);
        if (bytes.empty()) {
            if (out.error.empty() && depth == 0)
                out.error = std::format("template \"{}\" not found", p);
            continue;
        }
        const Template t = parse_tpl(bytes);
        if (!t.valid) {
            if (out.error.empty()) out.error = std::format("{}: {}", p, t.error);
            continue;
        }
        for (const auto& [name, v] : t.vars) out.vars.emplace(name, v);
        for (const std::string& inc : t.includes)
            queue.emplace_back(normalise_template_path(inc), depth + 1);
        out.valid = true;
    }
    return out;
}

}  // namespace gdarc
