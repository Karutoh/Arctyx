#pragma once

#include <ehs/Str.h>

enum class TokenT : ehs::UInt_8
{
	UNKNOWN,
	SEPARATOR,
	BOOLEAN,
	NUMBER,
	STRING,
	CHARACTER,
	KEYWORD,
	TYPE,
	IDENTIFIER,
	UNARY_OPERATOR,
	COMPOUND_OPERATOR,
	ENCAPSULATOR,
	EOL
};

class EHS_LIB_IO Token
{
private:
	TokenT type;
	ehs::Str_8 value;

public:
	Token();

	Token(const TokenT &type, ehs::Str_8 value);

	Token(Token &&token) noexcept;

	Token(const Token &token);

	Token &operator=(Token &&token) noexcept;

	Token &operator=(const Token &token);

	void SetType(const TokenT &newType);

	TokenT GetType() const;

	/// Source spelling. A string or character literal returns a lone quote, so its contents never
	/// compare equal to punctuation or a keyword.
	const ehs::Str_8 &GetValue() const;

	/// Contents of a string or character literal.
	const ehs::Str_8 &GetLiteral() const;
};
