#include "../std/Console.arc"

Namespace ehs
{
	Namespace Codegen
	{
		Const UInt_64 K_MENU = 28
		Const UInt_64 K_TAB = 30
		Const UInt_64 K_PAD = 8
		Const UInt_64 K_OPCODE = 9

		UInt_64 Add(UInt_64 a, UInt_64 b)
		{
			Return a + b
		}

		UInt_64 Hit(UInt_64 mx, UInt_64 my)
		{
			UInt_64 menuH = K_MENU
			UInt_64 tabBot = menuH + K_TAB
			if (my < menuH)
			{
				UInt_64 xMin = 100
				if (mx >= xMin)
				{
					if (mx < xMin + 30)
						Return 1
				}
				if (mx >= xMin + 32)
				{
					if (mx < xMin + 62)
						Return 2
				}
				Return 0
			}
			if (my < tabBot)
			{
				if (mx >= K_PAD)
				{
					if (mx < K_PAD + 128)
						Return 8
				}
			}
			Return 0
		}

		UInt_64 NestedHit()
		{
			/* Nested call args must keep outer paren matching. */
			Return Hit(Add(90, 20), Add(1, 1))
		}

		UInt_64 Opcode()
		{
			Return K_OPCODE
		}

		/* String-init locals live in .data; returning their address must stay valid. */
		Char_8 *ArchName(UInt_64 i)
		{
			Char_8 a0[] = "x64"
			Char_8 a1[] = "arm"
			if (i == 0)
				Return a0
			Return a1
		}

		/* Caller before callee: must not patch call to text offset 0 / ELF entry. */
		UInt_64 FwdCaller()
		{
			Return FwdCallee()
		}

		UInt_64 FwdCallee()
		{
			Return 42
		}

		/* Block-scoped locals must not steal later same-name slots (Studio HandleInput bug). */
		UInt_64 ShadowClick(UInt_64 wheel, UInt_64 cx, UInt_64 cy)
		{
			if (wheel != 0)
			{
				UInt_64 my = 999
				UInt_64 mx = 999
				if (my == 0)
					Return mx
			}
			UInt_64 mx = cx
			UInt_64 my = cy
			Return mx + my
		}

		UInt_64 ScrollBase()
		{
			Return 10
		}

		/* Decl init `Call() + a + b` must keep the arithmetic (caret line math). */
		UInt_64 CallPlus(UInt_64 lineInView)
		{
			UInt_64 lineNo = ScrollBase() + lineInView + 1
			Return lineNo
		}

		UInt_64 Four()
		{
			Return 4
		}

		/* `Return Call() * k + pad` must not drop the operators (Studio MenuLabelW). */
		UInt_64 ReturnCallMul()
		{
			Return Four() * 12 + 24 + 24
		}

		/* Parenthesized multiply/divide must not be parsed as a pointer cast. */
		UInt_64 ParenMulDiv()
		{
			UInt_64 hi = 2
			UInt_64 v = 1
			v = v | (hi * 4294967296)
			UInt_64 trackH = 100
			UInt_64 view = 4
			UInt_64 rows = 10
			UInt_64 th = (trackH * view) / rows
			UInt_64 s = 8
			UInt_64 lx = 16
			lx = lx / (s * 8)
			if (v != 8589934593)
				Return 0
			if (th != 40)
				Return 0
			if (lx != 0)
				Return 0
			Return 1
		}

		Void FillPair(UInt_64 *outA, UInt_64 *outB, UInt_64 a, UInt_64 b)
		{
			*outA = a
			*outB = b
			Return
		}

		/* &local must yield a writable address for out-params.
		   Values >255 catch byte-sized *ptr stores (UInt_64* pointee width). */
		UInt_64 AddrOut()
		{
			UInt_64 x = 0
			UInt_64 y = 0
			FillPair(&x, &y, 300, 40)
			if (x != 300)
				Return 0
			if (y != 40)
				Return 0
			Return x + y
		}

		Void CopyZ(Char_8 *dst, Char_8 *src, UInt_64 cap)
		{
			UInt_64 i = 0
			While (i + 1 < cap)
			{
				UInt_64 ch = src[i]
				ch = ch & 255
				dst[i] = ch
				if (ch == 0)
					Return
				++i
			}
			dst[cap - 1] = 0
			Return
		}

		/* String-literal call args AddSymbol($lit.*) and realloc globalSymbols;
		   callee Symbol* must not be used after arg eval (was SIGSEGV/bad_alloc). */
		UInt_64 StrLitCall()
		{
			Char_8 arch[64]
			Char_8 target[64]
			Char_8 mode[32]
			CopyZ(arch, "x64", 64)
			CopyZ(target, "linux", 64)
			CopyZ(mode, "debug", 32)
			UInt_64 a0 = arch[0]
			a0 = a0 & 255
			UInt_64 t0 = target[0]
			t0 = t0 & 255
			if (a0 != 120)
				Return 0
			if (t0 != 108)
				Return 0
			Return 1
		}

		/* Args past the register limit must arrive via the stack (SysV 7th+). */
		UInt_64 Sum8(UInt_64 a, UInt_64 b, UInt_64 c, UInt_64 d, UInt_64 e, UInt_64 f, UInt_64 g, UInt_64 h)
		{
			Return a + b + c + d + e + f + g + h
		}

		UInt_64 StackArgs()
		{
			UInt_64 s = Sum8(1, 2, 3, 4, 5, 6, 7, 8)
			if (s != 36)
				Return 0
			Return s
		}

		UInt_64 g_ctor_sum = 0

		/* New Type(...) must pass this + all user args (including stack slots). */
		Class Pack
		{
			Pack(UInt_64 a, UInt_64 b, UInt_64 c, UInt_64 d, UInt_64 e, UInt_64 f, UInt_64 g)
			{
				g_ctor_sum = a + b + c + d + e + f + g
			}
		}

		UInt_64 CtorStackArgs()
		{
			g_ctor_sum = 0
			Pack *p = New Pack(1, 2, 3, 4, 5, 6, 7)
			Del p
			Return g_ctor_sum
		}

		UInt_8 g_brace[4] = {10, 20, 30, 40}
		UInt_8 g_brace_unsized[] = {7, 8, 9}

		UInt_64 BraceInit()
		{
			UInt_8 a[4] = {10, 20, 30, 40}
			if (a[0] != 10)
				Return 0
			if (a[1] != 20)
				Return 0
			if (a[2] != 30)
				Return 0
			if (a[3] != 40)
				Return 0
			UInt_8 b[] = {7, 8, 9}
			if (b[0] != 7)
				Return 0
			if (b[2] != 9)
				Return 0
			UInt_8 z[3] = {1, 2}
			if (z[2] != 0)
				Return 0
			Char_8 c[3] = {'A', 'B', 0}
			if (c[0] != 65)
				Return 0
			if (g_brace[3] != 40)
				Return 0
			if (g_brace_unsized[1] != 8)
				Return 0
			Return 1
		}

		UInt_64 g_u64[3]

		/* UInt_64 arrays must keep values above 255. */
		UInt_64 UInt64Array()
		{
			g_u64[0] = 592
			g_u64[2] = 700
			if (g_u64[0] != 592)
				Return 0
			if (g_u64[1] != 0)
				Return 0
			if (g_u64[2] != 700)
				Return 0
			UInt_64 loc[3]
			loc[1] = 592
			if (loc[0] != 0)
				Return 0
			if (loc[1] != 592)
				Return 0
			UInt_64 idx = 1
			if (loc[idx] != 592)
				Return 0
			if (g_u64[idx + 1] != 700)
				Return 0
			Return 1
		}
	}
}

UInt_8 Main(const Char_8 *args)
{
	UInt_64 a = 10
	UInt_64 b = 20
	UInt_64 c = 5
	/* Binary-op LHS spill: must NOT become always-true (b < b+c). */
	if (a < b + c)
	{
		Char_8 ok1[] = "cmp ok"
		ehs::Console::WriteLn(ok1, 6)
	}
	else
	{
		Char_8 bad1[] = "cmp fail"
		ehs::Console::WriteLn(bad1, 8)
		Return 1
	}

	UInt_64 h = ehs::Codegen::Hit(110, 5)
	if (h != 1)
	{
		Char_8 bad2[] = "hit fail"
		ehs::Console::WriteLn(bad2, 8)
		Return 2
	}

	UInt_64 n = ehs::Codegen::NestedHit()
	if (n != 1)
	{
		Char_8 bad3[] = "nest fail"
		ehs::Console::WriteLn(bad3, 9)
		Return 3
	}

	if (ehs::Codegen::Opcode() != 9)
	{
		Char_8 bad4[] = "const fail"
		ehs::Console::WriteLn(bad4, 10)
		Return 4
	}

	Char_8 *name = ehs::Codegen::ArchName(0)
	UInt_64 c0 = name[0]
	c0 = c0 & 255
	UInt_64 c1 = name[1]
	c1 = c1 & 255
	if (c0 != 120)
	{
		Char_8 bad5[] = "strret fail"
		ehs::Console::WriteLn(bad5, 11)
		Return 5
	}
	if (c1 != 54)
	{
		Char_8 bad6[] = "strret2 fail"
		ehs::Console::WriteLn(bad6, 12)
		Return 6
	}

	if (ehs::Codegen::FwdCaller() != 42)
	{
		Char_8 bad7[] = "fwdcall fail"
		ehs::Console::WriteLn(bad7, 12)
		Return 7
	}

	if (ehs::Codegen::ShadowClick(0, 3, 4) != 7)
	{
		Char_8 bad8[] = "shadow fail"
		ehs::Console::WriteLn(bad8, 11)
		Return 8
	}

	if (ehs::Codegen::CallPlus(3) != 14)
	{
		Char_8 bad9[] = "callplus fail"
		ehs::Console::WriteLn(bad9, 12)
		Return 9
	}

	if (ehs::Codegen::ReturnCallMul() != 96)
	{
		Char_8 bad9b[] = "retcallmul fail"
		ehs::Console::WriteLn(bad9b, 14)
		Return 11
	}

	if (ehs::Codegen::ParenMulDiv() != 1)
	{
		Char_8 bad9c[] = "parenmul fail"
		ehs::Console::WriteLn(bad9c, 12)
		Return 17
	}

	if (ehs::Codegen::AddrOut() != 340)
	{
		Char_8 bad10[] = "addrout fail"
		ehs::Console::WriteLn(bad10, 12)
		Return 10
	}

	if (ehs::Codegen::StrLitCall() != 1)
	{
		Char_8 bad11[] = "strlitcall fail"
		ehs::Console::WriteLn(bad11, 14)
		Return 12
	}

	if (ehs::Codegen::StackArgs() != 36)
	{
		Char_8 bad12[] = "stackargs fail"
		ehs::Console::WriteLn(bad12, 14)
		Return 13
	}

	if (ehs::Codegen::CtorStackArgs() != 28)
	{
		Char_8 bad13[] = "ctorstack fail"
		ehs::Console::WriteLn(bad13, 14)
		Return 14
	}

	if (ehs::Codegen::BraceInit() != 1)
	{
		Char_8 bad14[] = "braceinit fail"
		ehs::Console::WriteLn(bad14, 14)
		Return 15
	}

	if (ehs::Codegen::UInt64Array() != 1)
	{
		Char_8 bad15[] = "u64array fail"
		ehs::Console::WriteLn(bad15, 13)
		Return 16
	}

	Char_8 done[] = "codegen ok"
	ehs::Console::WriteLn(done, 10)
	Return 0
}
