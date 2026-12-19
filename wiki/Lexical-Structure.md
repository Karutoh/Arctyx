# Lexical Structure

## Statements

A statement ends at a newline or at `;`. Blank lines are ignored. Consecutive end-of-line markers collapse.

Inside `(` and `[`, `;` is a separator. `For` uses that rule for its three clauses:

```text
For (UInt_64 i = 0; i < 10; ++i)
{
	sum = sum + i
}
```

## Comments

```text
// line comment

/* block
   comment */
```

Braces and quotes inside comments are ignored by the parser.

## Identifiers

An identifier starts with a letter or `_` and continues with letters, digits, or `_`.

Primitive type names are case-sensitive: `UInt_64` is a type, `uint_64` is not.

Keywords are case-insensitive: `Return`, `return`, and `RETURN` are the same keyword.

`True` and `False` are boolean literals. They are also case-insensitive.

`Alias` is a declaration keyword only when it is the first token of a line. Elsewhere, `alias` is an identifier.

## Keywords

`If`, `Elif`, `Else`, `While`, `For`, `Return`, `Break`, `Continue`, `Const`, `Class`, `Struct`, `Prot`, `Priv`, `Static`, `New`, `Del`, `DelArr`, `Enum`, `Namespace`, `Syscall`, `Extern`, `IsA`, `TypeOf`, `FnAddr`, `DataAddr`, `Move`, `Alias`.

`Pub` is rejected. Declarations are public unless marked `Priv` or `Prot`.

## Numbers

Integer literals are decimal digits:

```text
0
42
4294967285
```

Floating-point literals contain a decimal point:

```text
1.5
4.0
```

Hexadecimal and binary prefixes are outside the current lexer.

A leading `-` is a unary operator, so `-1.5` is negation of `1.5`.

## Characters

A character literal is one character in single quotes:

```text
'A'
'\n'
'\t'
'\r'
'\0'
'\\'
'\''
```

A character literal longer than one character is an error.

## Strings

A string literal is written in double quotes:

```text
"hello"
""
"{ ok }"
```

Recognized escapes:

| Escape | Value |
| --- | --- |
| `\n` | newline |
| `\t` | tab |
| `\r` | carriage return |
| `\0` | NUL |
| `\\` | backslash |
| `\"` | quote |
| `\'` | apostrophe |
| `\{` `\}` | brace |

Any other escaped character is kept as that character.

String literals used as values are stored in `.data`. A `Char_8` array initialized from a string copies those bytes, including a trailing NUL when the initializer is a string.

## Directives

```text
#include "unit.arc"
#library "unit.arclib"
```

See [Includes and Libraries](Includes-and-Libraries.md).
