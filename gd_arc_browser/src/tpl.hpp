// Reader for Grim Dawn .tpl templates -- the schema behind every database
// record.
//
// A record in an .arz (or the .dbr text it came from) is a bare list of
// name/value pairs: the field's declared type, its documentation and its
// default all live in the template the record names in its `templateName`
// field. The 781 templates ship in database/templates.arc.
//
// The format is plain text, nested blocks:
//
//   Group
//   {
//       name = "Offensive Global"
//       type = "list"
//
//       Variable
//       {
//           name         = "offensiveGlobalChance"
//           class        = "array"
//           type         = "real"
//           description  = ""
//           value        = ""
//           defaultValue = "100"
//       }
//   }
//
// Every Group carries exactly `name` and `type`; every Variable carries exactly
// `name`, `class`, `type`, `description`, `value` and `defaultValue`. That holds
// for all 28,224 variables in all 781 shipped templates, so the parser treats a
// missing key as a malformed file rather than a case to tolerate.
//
// A variable of type `include` is not a field: its defaultValue names another
// template whose variables are merged in.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace gdarc {

struct TemplateVar {
    std::string name;
    std::string type;           // real, int, string, bool, equation, file_dbr, ...
    std::string cls;            // variable, array, static, picklist
    std::string description;
    std::string defaultValue;
    std::string group;          // the enclosing Group's name
};

struct Template {
    bool valid{false};
    std::string error;
    std::string path;

    // Field name -> declaration. Record field names match template variable
    // names exactly, including case.
    std::map<std::string, TemplateVar> vars;

    // Templates pulled in by `include` variables, in the order encountered.
    std::vector<std::string> includes;

    [[nodiscard]] const TemplateVar* find(const std::string& name) const;
};

// Parses one template. Does not follow includes.
[[nodiscard]] Template parse_tpl(std::span<const std::uint8_t> text);

// Returns the bytes of a template by its archive path, or empty.
using TemplateResolver = std::function<std::vector<std::uint8_t>(const std::string&)>;

// Parses `path` and merges everything its includes declare, to a depth cap.
// A variable declared by the outer template wins over an included one.
[[nodiscard]] Template load_template(const std::string& path, const TemplateResolver& resolve,
                                     int maxDepth = 8);

// Normalises a template reference to the form used inside templates.arc:
// backslashes become slashes and a leading "database/templates/" is dropped.
[[nodiscard]] std::string normalise_template_path(std::string ref);

}  // namespace gdarc
