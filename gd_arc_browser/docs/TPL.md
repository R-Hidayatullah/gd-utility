# `.tpl` — record templates

The schema behind every database record. 781 templates ship in
`database/templates.arc`, declaring 28,224 variables between them.

A record in an `.arz` is a bare list of name/value pairs — the field's type, its
documentation, its default and the group it belongs to all live in the template
the record names in `templateName`.

Implementation: [`../src/tpl.hpp`](../src/tpl.hpp),
[`../src/tpl.cpp`](../src/tpl.cpp).

## Format

Plain text, nested blocks, `key = "value"` inside them:

```
Group
{
	name = "All Groups"
	type = "list"

	Group
	{
		name = "Offensive Global"
		type = "list"

		Variable
		{
			name         = "offensiveGlobalChance"
			class        = "array"
			type         = "real"
			description  = ""
			value        = ""
			defaultValue = "100"
		}
	}
}
```

Groups nest; variables do not. The block keyword sits on its own line, and the
opening brace on the next.

**Every block carries exactly the same keys**, with no optional ones: a `Group`
has `name` and `type`, a `Variable` has `name`, `class`, `type`, `description`,
`value` and `defaultValue`. That holds for all 2,969 groups and all 28,224
variables in all 781 templates, so a missing key means a malformed file rather
than a case to tolerate.

## `Variable.type`

| type | variables | meaning |
|---|---|---|
| `real` | 7,638 | float |
| `file_dbr` | 5,524 | path to another record |
| `string` | 5,129 | |
| `int` | 3,652 | |
| `file_anm` | 2,542 | path to an animation |
| `include` | 943 | **not a field** — see below |
| `equation` | 894 | a formula evaluated by the engine |
| `bool` | 867 | |
| `file_tex` | 458 | |
| `file_snd` | 232 | |
| `eqnVariable` | 229 | a name usable inside an `equation` |
| `file_msh` | 54 | |
| `file_fnt` | 24 | |
| `file_ssh` | 18 | |
| `file_qst` | 12 | |
| `file_cnv` | 2 | |
| `file_lua`, `file_pfx`, `file_txt`, `file_wav,mp3`, `file_wav,ogg` | 1 each | |
| `***UNKNOWN***` | 1 | a stray in the shipped data |

The `file_*` types are what make the database a graph: they say which asset a
path field points at, so a `file_msh` value can be resolved into `Creatures.arc`
and a `file_dbr` into another record.

All of them are stored as **string** (type 2) in the packed `.arz`, along with
`equation` and `eqnVariable`. The four packed types map many-to-one onto these.

## `Variable.class`

| class | variables | meaning |
|---|---|---|
| `variable` | 22,672 | an ordinary single value |
| `array` | 2,564 | multiple values, stored as `count > 1` in the `.arz` |
| `static` | 1,954 | fixed by the template, not editable per record |
| `picklist` | 1,034 | one of an enumerated set |

## `Group.type`

`list` (2,172) or `system` (797). `system` marks the header group that carries
`ActorName`, `Class` and `FileDescription`; the browser uses group names only as
headings.

## Includes

A variable of type `include` is not a field. Its `defaultValue` names another
template whose variables are merged in:

```
Variable
{
	name         = "Include File"
	class        = "static"
	type         = "include"
	description  = ""
	value        = ""
	defaultValue = "database\Templates\TemplateBase\Weapon.tpl"
}
```

Note the backslashes and the `database\Templates\` prefix, neither of which
matches the paths inside `templates.arc` — entries there are flat and lowercase,
`weapon_sword.tpl`. References are normalised by swapping separators, dropping
the prefix and lowercasing.

Includes chain several levels deep: `weapon_sword.tpl` resolves to **1,173
variables** once its chain is followed. The loader walks them breadth-first with
a depth cap, so an outer declaration wins over an included one and a cycle
terminates.

## Measured

| check | result |
|---|---|
| templates | 781, all parsed |
| `Group` blocks | 2,969 |
| `Variable` blocks | 28,224 |
| blocks missing an expected key | none |
| records whose template resolves | 72,869 of 72,869 |
| record fields the template declares | 23,435,952 of 23,650,907 (**99.09%**) |

That last figure is the real test of this parser: it is a prediction about
23.6 million fields decoded from a completely different file, and it comes out
at 99%.
