# Operators and Expressions

## Operators

| Operator | Meaning |
| --- | --- |
| `=` | assignment |
| `+` `-` `*` `/` `%` | arithmetic |
| `++` `--` | increment and decrement, prefix or postfix |
| `<` `>` `<=` `>=` `==` `!=` | comparison |
| `&&` `\|\|` | logical and, logical or |
| `&` `\|` `^` | bitwise and, or, xor |
| `<<` `>>` | shifts |
| `&` | address-of, in unary position |
| `*` | multiply, or dereference in unary position |
| `.` `->` | member access |
| `[]` | indexing |
| `(T)` | cast |

Logical conditions treat zero as false and any other value as true.

## Precedence

From lowest to highest binding among binary operators:

1. `||`
2. `&&`
3. `|`
4. `^`
5. `&`
6. `==` `!=`
7. `<` `>` `<=` `>=`
8. `<<` `>>`
9. `+` `-`
10. `*` `/` `%`

Parentheses group subexpressions. The splitter prefers the lowest-precedence operator, scanning from the left and keeping the rightmost operator of that precedence.

## Assignment

```text
n = n + 1
++n
n++
```

`Const` bindings reject assignment and increment. See [Visibility, Static, and Const](Visibility-Static-and-Const.md).

## Integer and float arithmetic

Integer operators use the width of the operands after conversion. Signed overflow wraps. Division and remainder use the CPU instruction for the operand types.

Float operators use `Float_32` or `Float_64` arithmetic. Mixing an integer with a float converts the integer to float.

## Comparisons

Comparisons produce a truth value used by `If`, `While`, `For`, and boolean assignment.

## Logical operators

`&&` and `||` combine conditions. A condition is false when the evaluated value is zero.

## Calls in expressions

```text
UInt_64 n = Add(90, 20) + Add(1, 1)
Return Four() * 12 + 24
UInt_64 lineNo = ScrollBase() + lineInView + 1
```

Nested calls and arithmetic after a call are part of the same expression.

## Multi-value expressions

A function that returns several values is used as a call on the right of a multi-value assignment. See [Functions](Functions.md).

A single destination may take the first return value:

```text
UInt_64 first = Pair(11, 12)
```

## Class operators

When the left operand is a class object, `+`, `==`, `=`, and the other overloadable operators call the class method of that name. See [Move, Copy, and Operator Overloads](Move-Copy-and-Operators.md).
