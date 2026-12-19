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
		Console.WriteLn(ok1, 6)
	}
	else
	{
		Char_8 bad1[] = "cmp fail"
		Console.WriteLn(bad1, 8)
		Return 1
	}

	UInt_64 h = Codegen.Hit(110, 5)
	if (h != 1)
	{
		Char_8 bad2[] = "hit fail"
		Console.WriteLn(bad2, 8)
		Return 2
	}

	UInt_64 n = Codegen.NestedHit()
	if (n != 1)
	{
		Char_8 bad3[] = "nest fail"
		Console.WriteLn(bad3, 9)
		Return 3
	}

	if (Codegen.Opcode() != 9)
	{
		Char_8 bad4[] = "const fail"
		Console.WriteLn(bad4, 10)
		Return 4
	}

	Char_8 *name = Codegen.ArchName(0)
	UInt_64 c0 = name[0]
	c0 = c0 & 255
	UInt_64 c1 = name[1]
	c1 = c1 & 255
	if (c0 != 120)
	{
		Char_8 bad5[] = "strret fail"
		Console.WriteLn(bad5, 11)
		Return 5
	}
	if (c1 != 54)
	{
		Char_8 bad6[] = "strret2 fail"
		Console.WriteLn(bad6, 12)
		Return 6
	}

	if (Codegen.FwdCaller() != 42)
	{
		Char_8 bad7[] = "fwdcall fail"
		Console.WriteLn(bad7, 12)
		Return 7
	}

	if (Codegen.ShadowClick(0, 3, 4) != 7)
	{
		Char_8 bad8[] = "shadow fail"
		Console.WriteLn(bad8, 11)
		Return 8
	}

	if (Codegen.CallPlus(3) != 14)
	{
		Char_8 bad9[] = "callplus fail"
		Console.WriteLn(bad9, 12)
		Return 9
	}

	if (Codegen.ReturnCallMul() != 96)
	{
		Char_8 bad9b[] = "retcallmul fail"
		Console.WriteLn(bad9b, 14)
		Return 11
	}

	if (Codegen.AddrOut() != 340)
	{
		Char_8 bad10[] = "addrout fail"
		Console.WriteLn(bad10, 12)
		Return 10
	}

	if (Codegen.StrLitCall() != 1)
	{
		Char_8 bad11[] = "strlitcall fail"
		Console.WriteLn(bad11, 14)
		Return 12
	}

	if (Codegen.StackArgs() != 36)
	{
		Char_8 bad12[] = "stackargs fail"
		Console.WriteLn(bad12, 14)
		Return 13
	}

	if (Codegen.CtorStackArgs() != 28)
	{
		Char_8 bad13[] = "ctorstack fail"
		Console.WriteLn(bad13, 14)
		Return 14
	}

	if (Codegen.BraceInit() != 1)
	{
		Char_8 bad14[] = "braceinit fail"
		Console.WriteLn(bad14, 14)
		Return 15
	}

	Char_8 done[] = "codegen ok"
	Console.WriteLn(done, 10)
	Return 0
}
