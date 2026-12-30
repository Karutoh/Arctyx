#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 3 ]]; then
	echo "Usage: $0 <ArctyxTools> <tests-dir> <output-dir>" >&2
	exit 1
fi

tool=$1
tests_dir=$2
out_dir=$3

if [[ ! -f $tool && ! -f ${tool}.exe ]]; then
	echo "ArctyxTools was not found: $tool" >&2
	exit 1
fi
if [[ ! -f $tool && -f ${tool}.exe ]]; then
	tool=${tool}.exe
fi

# Library tests change directory before they run, so every path has to stay valid from there.
abspath() {
	local target=$1
	if [[ -d $target ]]; then
		(cd "$target" && pwd)
		return
	fi
	local dir base
	dir=$(dirname "$target")
	base=$(basename "$target")
	(cd "$dir" && printf '%s/%s\n' "$(pwd)" "$base")
}

tool=$(abspath "$tool")
tests_dir=$(abspath "$tests_dir")
mkdir -p "$out_dir"
out_dir=$(abspath "$out_dir")

exe_suffix=""
case "$tool" in
	*.exe|*.EXE) exe_suffix=.exe ;;
esac

# These programs compile and return 0 on every supported host.
run_ok=(
	address_of
	array_count
	array_fields
	array_length
	bare_field
	block_scope
	call_result_index
	cast_paths
	class_assign
	class_hash_if
	class_index
	class_sizeof_if
	class_list_init
	class_member_assign
	class_enum
	class_convert_assign
	class_convert_init
	class_operator
	const_ref_temp
	compile_if
	const_ptr
	const_ptr_binding
	copy_ctor_kind
	copy_members
	defer
	destructors
	compound_pointer
	enum_flags
	enum_size
	enum_type
	float_impl
	free_operator
	global_init
	global_later
	global_object_array
	global_object_init
	global_object_value
	global_pointer
	if_else
	index_field
	inheritance
	keyword_ident
	inherited_assign
	integer_rules
	lang_features
	literal_punctuation
	method_multi_return
	method_owner
	method_template
	move
	object_lifetime
	object_lifetime_fields
	pointer_conversion
	ref_argument
	ref_template
	nested_method_call
	not_op
	ns_enum
	ns_types
	operator_override
	overload_return default_args member_index type_check
	pointer_arrays
	pointer_return
	reference_return
	scoped_path
	self_ptr_array
	sizeof_compare
	static_local
	static_method_template
	step_value
	struct_fields
	switch
	value_param
)

# These programs are rejected at compile time on every supported host.
compile_fail=(
	alias_bad_file
	alias_bad_local
	alias_bad_prim
	array_count_var
	array_field_const
	array_too_many
	call_result_const
	class_contains_itself
	class_enum_priv
	class_enum_priv_child
	class_enum_prot
	class_enum_short
	class_hash_missing
	class_in_class
	class_in_struct
	class_in_template
	class_list_no_ctor
	class_member_const
	const_address
	const_arg_error
	copy_blocked
	extra_class_parent
	enum_bad_type
	enum_count_past
	compound_array
	compound_char_array
	compound_char_ptr_add
	compound_char_ptr_sub
	compound_char_ptr_mul
	compound_char_ptr_div
	compound_char_ptr_field
	enum_too_large
	operator_number_ptr_assign
	operator_number_ptr_binary
	step_array
	enum_too_small
	enum_value_twice
	enum_value_unknown
	for_bad_step
	function_no_body
	global_pointer_const
	hash_else_stray
	hash_if_runtime
	move_copy_error
	multi_return_object
	nested_method_const
	no_array_length
	ns_class_error
	ns_function_error
	ns_template_arg_error
	ns_template_error
	ref_temp_error
	step_const
	step_object
	struct_ctor
	struct_dtor
	struct_in_class
	struct_inherit
	struct_method
	struct_method_template
	unknown_statement
)

prepare_binary() {
	local bin=$1
	chmod +x "$bin" 2>/dev/null || true
	if [[ "$(uname -s)" == "Darwin" ]]; then
		codesign --force --sign - "$bin"
	fi
}

failed=0

for name in "${run_ok[@]}"; do
	src="$tests_dir/$name.actx"
	bin="$out_dir/$name$exe_suffix"
	echo "=== $name: compile ==="
	if ! "$tool" "$src" "$bin"; then
		echo "FAIL $name: compile expected success" >&2
		failed=1
		continue
	fi
	prepare_binary "$bin"
	echo "=== $name: run ==="
	set +e
	"$bin"
	status=$?
	set -e
	echo "$name exit: $status (expected 0)"
	if [[ "$status" -ne 0 ]]; then
		echo "FAIL $name: expected return 0, got $status" >&2
		failed=1
	fi
done

for name in "${compile_fail[@]}"; do
	src="$tests_dir/$name.actx"
	bin="$out_dir/$name$exe_suffix"
	echo "=== $name: compile (expect failure) ==="
	set +e
	"$tool" "$src" "$bin"
	status=$?
	set -e
	echo "$name compile exit: $status (expected nonzero)"
	if [[ "$status" -eq 0 ]]; then
		echo "FAIL $name: expected compile failure" >&2
		failed=1
	fi
done

# A project names a shared library without its extension. The target picks the file.
lib_dir="$out_dir/project_library"
rm -rf "$lib_dir"
mkdir -p "$lib_dir"
cp "$tests_dir"/project_library/* "$lib_dir/"

check_project() {
	local project=$1 target=$2 expected=$3 log status=0
	echo "=== project_library: $project for $target ==="
	log=$("$tool" --target "$target" -o "$lib_dir/use_$target" "$lib_dir/$project.arctyx" 2>&1) || status=$?
	if [[ $status -ne 0 ]]; then
		echo "$log"
		echo "FAIL project_library $project: compile expected success for $target" >&2
		failed=1
	elif [[ "$log" != *"/$expected..."* ]]; then
		echo "$log"
		echo "FAIL project_library $project: expected $expected for $target" >&2
		failed=1
	fi
}

for pair in linux:so windows:dll macos:dylib; do
	target=${pair%%:*}
	ext=${pair##*:}
	# Only this target's library exists, so a wrong extension cannot link.
	rm -f "$lib_dir"/math.so "$lib_dir"/math.dll "$lib_dir"/math.dylib "$lib_dir"/math.arclib
	if ! "$tool" --shared --arch x64 --target "$target" "$lib_dir/math.actx" "$lib_dir/math.$ext" ||
		! "$tool" --library --arch x64 --target "$target" "$lib_dir/math.actx" "$lib_dir/math.arclib"; then
		echo "FAIL project_library: library build failed for $target" >&2
		failed=1
		continue
	fi
	check_project shared "$target" "math.$ext"
	check_project legacy "$target" "math.$ext"
	check_project static "$target" "math.arclib"
done

# Only .actx is a source extension, for the input and for includes.
ext_dir="$out_dir/source_extension"
rm -rf "$ext_dir"
mkdir -p "$ext_dir"
printf 'UInt_8 Main(Const Char_8 *args)\n{\n\tReturn 0\n}\n' > "$ext_dir/input.arc"
printf 'UInt_64 Unit()\n{\n\tReturn 1\n}\n' > "$ext_dir/unit.arc"
for name in unit unit.arc; do
	printf '#Include "%s"\n\nUInt_8 Main(Const Char_8 *args)\n{\n\tReturn 0\n}\n' "$name" > "$ext_dir/include_$name.actx"
done
for src in input.arc include_unit.actx include_unit.arc.actx; do
	echo "=== source_extension: $src (expect failure) ==="
	if "$tool" "$ext_dir/$src" "$ext_dir/out$exe_suffix"; then
		echo "FAIL source_extension $src: expected compile failure" >&2
		failed=1
	fi
done

# Static libraries with globals, strings and vtables, linked next to a program with its own.
static_dir="$out_dir/static_library"
rm -rf "$static_dir"
mkdir -p "$static_dir"
cp "$tests_dir"/static_library/* "$static_dir/"

# Builds the three libraries and the program. Extra arguments select the target.
build_static() {
	local bin=$1
	shift
	"$tool" --library "$@" "$static_dir/values.actx" "$static_dir/values.arclib" &&
		"$tool" --library "$@" "$static_dir/shapes.actx" "$static_dir/shapes.arclib" &&
		"$tool" --library "$@" -o "$static_dir/nested.arclib" "$static_dir/values.arclib" "$static_dir/nested.actx" ||
		return 1
	"$tool" "$@" -o "$bin" "$static_dir/nested.arclib" "$static_dir/values.arclib" \
		"$static_dir/shapes.arclib" "$static_dir/use.actx"
}

for target in linux windows macos; do
	for arch in x64 aarch64; do
		echo "=== static_library: $target $arch ==="
		if ! build_static "$static_dir/use_${target}_$arch" --arch "$arch" --target "$target"; then
			echo "FAIL static_library: link failed for $target $arch" >&2
			failed=1
		fi
	done
done

echo "=== static_library: run ==="
static_bin="$static_dir/use$exe_suffix"
if build_static "$static_bin"; then
	prepare_binary "$static_bin"
	status=0
	"$static_bin" || status=$?
	echo "static_library exit: $status (expected 0)"
	if [[ $status -ne 0 ]]; then
		echo "FAIL static_library: expected return 0, got $status" >&2
		failed=1
	fi
else
	echo "FAIL static_library: link failed for this host" >&2
	failed=1
fi

# Builds tests/$1/$2.actx and tests/$1/$3.actx as KIND (--library or --shared) with extension EXT,
# then use.actx with both.
build_library_test() {
	local dir=$1 first=$2 second=$3 kind=$4 ext=$5 bin=$6
	shift 6
	"$tool" "$kind" "$@" -o "$dir/lib$first.$ext" "$dir/$first.actx" || return 1
	if [[ $first == base ]]; then
		"$tool" "$kind" "$@" -o "$dir/lib$second.$ext" "$dir/lib$first.$ext" "$dir/$second.actx" || return 1
	else
		"$tool" "$kind" "$@" -o "$dir/lib$second.$ext" "$dir/$second.actx" || return 1
	fi
	"$tool" "$@" -o "$bin" "$dir/lib$first.$ext" "$dir/lib$second.$ext" "$dir/use.actx"
}

case "$(uname -s)" in
	Darwin) host_ext=dylib ;;
	Linux) host_ext=so ;;
	*) host_ext=dll ;;
esac

# library_globals: global objects are constructed before Main, and the second library uses the first.
# library_classes: a program creates and extends the classes of two libraries that do not know each other.
for libs in library_globals:base:upper library_classes:shapes:sounds; do
	IFS=: read -r name first second <<< "$libs"
	lib_dir="$out_dir/$name"
	rm -rf "$lib_dir"
	mkdir -p "$lib_dir"
	cp "$tests_dir/$name"/* "$lib_dir/"

	for target in linux:so windows:dll macos:dylib; do
		for pair in "--library:arclib" "--shared:${target##*:}"; do
			echo "=== $name: ${target%%:*} ${pair%%:*} ==="
			if ! build_library_test "$lib_dir" "$first" "$second" "${pair%%:*}" "${pair##*:}" \
				"$lib_dir/use_${target%%:*}" --arch x64 --target "${target%%:*}"; then
				echo "FAIL $name: link failed for ${target%%:*} ${pair%%:*}" >&2
				failed=1
			fi
		done
	done

	for pair in "--library:arclib" "--shared:$host_ext"; do
		echo "=== $name: run ${pair%%:*} ==="
		lib_bin="$lib_dir/use$exe_suffix"
		status=1
		if build_library_test "$lib_dir" "$first" "$second" "${pair%%:*}" "${pair##*:}" "$lib_bin"; then
			prepare_binary "$lib_bin"
			if [[ ${pair%%:*} == --shared ]]; then
				prepare_binary "$lib_dir/lib$first.$host_ext"
				prepare_binary "$lib_dir/lib$second.$host_ext"
			fi
			status=0
			(cd "$lib_dir" && LD_LIBRARY_PATH=. DYLD_LIBRARY_PATH=. "./use$exe_suffix") || status=$?
		fi
		echo "$name exit: $status (expected 0)"
		if [[ $status -ne 0 ]]; then
			echo "FAIL $name ${pair%%:*}: expected return 0, got $status" >&2
			failed=1
		fi
	done
done

# library_class_fields: a consumer instantiates a library class template and uses its fields.
field_dir="$out_dir/library_class_fields"
rm -rf "$field_dir"
mkdir -p "$field_dir"
cp "$tests_dir/library_class_fields"/* "$field_dir/"
echo "=== library_class_fields: build ==="
if ! "$tool" --shared -o "$field_dir/libbox.$host_ext" "$field_dir/box.actx" ||
	! "$tool" -o "$field_dir/use$exe_suffix" "$field_dir/libbox.$host_ext" "$field_dir/use.actx"; then
	echo "FAIL library_class_fields: compile or link failed" >&2
	failed=1
else
	prepare_binary "$field_dir/use$exe_suffix"
	prepare_binary "$field_dir/libbox.$host_ext"
	status=0
	(cd "$field_dir" && LD_LIBRARY_PATH=. DYLD_LIBRARY_PATH=. "./use$exe_suffix") || status=$?
	echo "library_class_fields exit: $status (expected 0)"
	if [[ $status -ne 0 ]]; then
		echo "FAIL library_class_fields: expected return 0, got $status" >&2
		failed=1
	fi
fi

# Debug rows of an expanded library template name the library source, not the program that uses it.
echo "=== library_template_lines ==="
if ! "$tool" --shared --arch x64 --target linux -o "$field_dir/libbox.so" "$field_dir/box.actx" ||
	! "$tool" --debug --arch x64 --target linux -o "$field_dir/lines" "$field_dir/libbox.so" "$field_dir/use.actx"; then
	echo "FAIL library_template_lines: compile or link failed" >&2
	failed=1
elif ! python3 - "$field_dir/lines" "$field_dir/box.actx" <<'PY'
import struct, sys
data = open(sys.argv[1], "rb").read()
source = open(sys.argv[2]).read().split("\n")
shoff, = struct.unpack_from("<Q", data, 40)
shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 58)
sections = [struct.unpack_from("<IIQQQQ", data, shoff + i * shentsize) for i in range(shnum)]
names = sections[shstrndx][4]
debug_line = None
for s in sections:
    if data[names + s[0]:].startswith(b".debug_line\0"):
        debug_line = data[s[4]:s[4] + s[5]]
if debug_line is None:
    raise SystemExit("no .debug_line")

def leb(at, signed=False):
    value = shift = 0
    while True:
        byte = debug_line[at]
        at += 1
        value |= (byte & 127) << shift
        shift += 7
        if byte < 128:
            break
    if signed and byte & 64:
        value -= 1 << shift
    return value, at

def text(at):
    end = debug_line.index(b"\0", at)
    return debug_line[at:end].decode(), end + 1

header_length, = struct.unpack_from("<I", debug_line, 6)
ops = 10 + header_length
at = 10 + 5
at += debug_line[at]
while debug_line[at]:
    _, at = text(at)
at += 1
files = []
while debug_line[at]:
    name, at = text(at)
    for _ in range(3):
        _, at = leb(at)
    files.append(name)

rows = set()
file = line = 1
at = ops
while at < len(debug_line):
    op = debug_line[at]
    at += 1
    if op == 0:
        size, at = leb(at)
        at += size
    elif op == 1:
        rows.add((files[file - 1], line))
    elif op == 3:
        delta, at = leb(at, True)
        line += delta
    elif op == 4:
        file, at = leb(at)
    else:
        raise SystemExit("unexpected line opcode %d" % op)

box = [n for f, n in rows if f == "box.actx"]
if not box:
    raise SystemExit("no rows for box.actx")
if any(n == 0 for _, n in rows):
    raise SystemExit("a row has no source line")
for n in box:
    if n > len(source) or source[n - 1].strip() in ("", "{", "}"):
        raise SystemExit("box.actx:%d is not a statement" % n)
PY
then
	echo "FAIL library_template_lines: wrong debug lines" >&2
	failed=1
fi

# A debug Linux shared library carries its own line info, so a debugger can step into it.
debug_so_dir="$out_dir/debug_so"
rm -rf "$debug_so_dir"
mkdir -p "$debug_so_dir"
printf 'UInt_64 Answer()\n{\n\tReturn 42\n}\n' > "$debug_so_dir/answer.actx"
echo "=== debug_so: linux ==="
for arch in x64 aarch64; do
	if ! "$tool" --debug --shared --arch "$arch" --target linux -o "$debug_so_dir/answer-$arch.so" "$debug_so_dir/answer.actx" ||
		! "$tool" --release --shared --arch "$arch" --target linux -o "$debug_so_dir/plain-$arch.so" "$debug_so_dir/answer.actx"; then
		echo "FAIL debug_so: compile failed for $arch" >&2
		failed=1
	elif ! python3 - "$debug_so_dir/answer-$arch.so" "$debug_so_dir/plain-$arch.so" <<'PY'
import struct, sys

def debug_sections(path):
    data = open(path, "rb").read()
    phoff, shoff = struct.unpack_from("<QQ", data, 32)
    phentsize, phnum, shentsize, shnum, shstrndx = struct.unpack_from("<HHHHH", data, 54)
    loads = []
    for i in range(phnum):
        kind, _, offset, _, _, filesz = struct.unpack_from("<IIQQQQ", data, phoff + i * phentsize)
        if kind == 1:
            loads.append((offset, offset + filesz))
    sections = [struct.unpack_from("<IIQQQQ", data, shoff + i * shentsize) for i in range(shnum)]
    names = sections[shstrndx][4]
    found = {}
    for name, _, _, _, offset, size in sections:
        start = names + name
        label = data[start:data.index(b"\0", start)].decode()
        if label.startswith(".debug_"):
            if any(offset < end and offset + size > begin for begin, end in loads):
                raise SystemExit(label + " is inside a loaded segment")
            found[label] = data[offset:offset + size]
    return found

debug = debug_sections(sys.argv[1])
for name in (".debug_abbrev", ".debug_info", ".debug_str", ".debug_line"):
    if not debug.get(name):
        raise SystemExit("missing " + name)
if b"answer.actx\0" not in debug[".debug_line"]:
    raise SystemExit("line info does not name answer.actx")
if debug_sections(sys.argv[2]):
    raise SystemExit("release library has debug sections")
PY
	then
		echo "FAIL debug_so: wrong debug sections for $arch" >&2
		failed=1
	fi
done

# A debug macOS dylib keeps segment vmaddrs in load-command order and leaves __LINKEDIT last.
debug_dylib_dir="$out_dir/debug_dylib"
rm -rf "$debug_dylib_dir"
mkdir -p "$debug_dylib_dir"
printf 'UInt_64 Answer()\n{\n\tReturn 42\n}\n' > "$debug_dylib_dir/answer.actx"
printf 'Extern UInt_64 Answer()\n\nUInt_8 Main(Const Char_8 *args)\n{\n\tIf (Answer() != 42)\n\t\tReturn 1\n\tReturn 0\n}\n' > "$debug_dylib_dir/use.actx"
echo "=== debug_dylib: macos ==="
debug_dylib_ok=1
for arch in x64 aarch64; do
	if ! "$tool" --debug --shared --arch "$arch" --target macos -o "$debug_dylib_dir/answer-$arch.dylib" "$debug_dylib_dir/answer.actx"; then
		echo "FAIL debug_dylib: compile failed for $arch" >&2
		failed=1
		debug_dylib_ok=0
	elif ! python3 - "$debug_dylib_dir/answer-$arch.dylib" <<'PY'
import struct, sys
path = sys.argv[1]
data = open(path, "rb").read()
magic, _, _, _, ncmds, sizeofcmds, _, _ = struct.unpack_from("<IiiIIIII", data, 0)
if magic != 0xFEEDFACF:
    raise SystemExit("not a Mach-O 64 dylib")
off = 32
segments = []
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from("<II", data, off)
    if cmd == 0x19:
        name = data[off + 8:off + 24].split(b"\0", 1)[0].decode()
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<QQQQ", data, off + 24)
        maxprot, initprot, nsects, flags = struct.unpack_from("<IIII", data, off + 56)
        segments.append((name, vmaddr, vmsize, initprot, filesize))
    off += cmdsize
if not segments or segments[-1][0] != "__LINKEDIT":
    raise SystemExit("last segment is not __LINKEDIT")
for prev, cur in zip(segments, segments[1:]):
    if cur[1] < prev[1]:
        raise SystemExit(f"{cur[0]} vmaddr is out of order")
dwarf = [seg for seg in segments if seg[0] == "__DWARF"]
if len(dwarf) != 1:
    raise SystemExit("missing __DWARF segment")
_, vmaddr, vmsize, initprot, filesize = dwarf[0]
if filesize == 0 or vmsize < filesize or initprot == 0:
    raise SystemExit("debug segment is not mapped")
linkedit = segments[-1]
if linkedit[1] < vmaddr + vmsize:
    raise SystemExit("__LINKEDIT overlaps __DWARF")
print("debug_dylib layout ok", path)
PY
	then
		echo "FAIL debug_dylib: Mach-O layout for $arch" >&2
		failed=1
		debug_dylib_ok=0
	fi
done
if [[ $debug_dylib_ok -eq 1 ]]; then
	echo "debug_dylib layout ok"
fi

# library_templates: a library stores a function template that starts with T, and a class method template.
lib_tpl_dir="$out_dir/library_templates"
rm -rf "$lib_tpl_dir"
mkdir -p "$lib_tpl_dir"
cp "$tests_dir/library_templates"/* "$lib_tpl_dir/"
echo "=== library_templates: build ==="
if ! "$tool" --library -o "$lib_tpl_dir/libmax.arclib" "$lib_tpl_dir/max.actx" ||
	! "$tool" --library -o "$lib_tpl_dir/libcalc.arclib" "$lib_tpl_dir/calc.actx" ||
	! "$tool" -o "$lib_tpl_dir/use$exe_suffix" "$lib_tpl_dir/libmax.arclib" "$lib_tpl_dir/libcalc.arclib" "$lib_tpl_dir/use.actx"; then
	echo "FAIL library_templates: compile or link failed" >&2
	failed=1
else
	prepare_binary "$lib_tpl_dir/use$exe_suffix"
	status=0
	"$lib_tpl_dir/use$exe_suffix" || status=$?
	echo "library_templates exit: $status (expected 0)"
	if [[ $status -ne 0 ]]; then
		echo "FAIL library_templates: expected return 0, got $status" >&2
		failed=1
	fi
fi

# More than a page of code next to data that is larger than the code.
large_src="$out_dir/large_data.actx"
{
	printf 'Static UInt_64 big[9000] = {1}\n\nUInt_8 Main(Const Char_8 *args)\n{\n\tUInt_64 x = 1\n\tConst Char_8 *s = "cat"\n\tbig[8999] = 7\n'
	for i in $(seq 120); do
		printf '\tx = x * 3 + %d\n\tIf (s[0] != 99)\n\t\tReturn 1\n' "$i"
	done
	printf '\tIf (big[0] != 1 || big[8999] != 7)\n\t\tReturn 2\n\tReturn 0\n}\n'
} > "$large_src"
echo "=== large_data ==="
large_bin="$out_dir/large_data$exe_suffix"
status=1
if "$tool" "$large_src" "$large_bin"; then
	prepare_binary "$large_bin"
	status=0
	"$large_bin" || status=$?
fi
if [[ $status -ne 0 ]]; then
	echo "FAIL large_data: expected return 0, got $status" >&2
	failed=1
fi

# library_namespace: templates, classes and enums of a library keep their namespace in the program that uses them.
ns_dir="$out_dir/library_namespace"
rm -rf "$ns_dir"
mkdir -p "$ns_dir"
cp "$tests_dir/library_namespace"/* "$ns_dir/"
for pair in "--library:arclib" "--shared:$host_ext"; do
	echo "=== library_namespace: ${pair%%:*} ==="
	ns_lib="$ns_dir/libbox.${pair##*:}"
	if ! "$tool" "${pair%%:*}" -o "$ns_lib" "$ns_dir/box.actx" ||
		! "$tool" -o "$ns_dir/use$exe_suffix" "$ns_lib" "$ns_dir/use.actx"; then
		echo "FAIL library_namespace ${pair%%:*}: compile or link failed" >&2
		failed=1
		continue
	fi
	prepare_binary "$ns_dir/use$exe_suffix"
	prepare_binary "$ns_lib"
	status=0
	(cd "$ns_dir" && LD_LIBRARY_PATH=. DYLD_LIBRARY_PATH=. "./use$exe_suffix") || status=$?
	echo "library_namespace exit: $status (expected 0)"
	if [[ $status -ne 0 ]]; then
		echo "FAIL library_namespace ${pair%%:*}: expected return 0, got $status" >&2
		failed=1
	fi
	# A short name outside of its namespace, a constant that stands where a type belongs, and hidden enums.
	for bad in use_short use_short_enum use_const_type use_priv_enum use_prot_enum; do
		if "$tool" -o "$ns_dir/$bad$exe_suffix" "$ns_lib" "$ns_dir/$bad.actx"; then
			echo "FAIL library_namespace ${pair%%:*}: expected $bad to be rejected" >&2
			failed=1
		fi
	done
done

# A library that was cut short is reported instead of crashing the compiler.
echo "=== damaged_library (expect failure) ==="
head -c 2000 "$out_dir/library_classes/libshapes.arclib" > "$out_dir/damaged.arclib"
status=0
"$tool" -o "$out_dir/damaged$exe_suffix" "$out_dir/damaged.arclib" "$tests_dir/switch.actx" || status=$?
if [[ $status -eq 0 || $status -gt 128 ]]; then
	echo "FAIL damaged_library: expected an error, got $status" >&2
	failed=1
fi

# Building over a larger file leaves nothing of it behind.
# Compare one output path with itself: a macOS signature includes the file name.
echo "=== overwrite ==="
"$tool" -o "$out_dir/overwritten$exe_suffix" "$tests_dir/switch.actx"
clean_size=$(wc -c < "$out_dir/overwritten$exe_suffix")
head -c 3000000 /dev/zero > "$out_dir/overwritten$exe_suffix"
"$tool" -o "$out_dir/overwritten$exe_suffix" "$tests_dir/switch.actx"
if [[ $(wc -c < "$out_dir/overwritten$exe_suffix") -ne $clean_size ]]; then
	echo "FAIL overwrite: the old file's end is still there" >&2
	failed=1
fi

# A symbol that nothing defines fails the link.
printf 'Extern UInt_64 Nope()\n\nUInt_8 Main(Const Char_8 *args)\n{\n\tReturn (UInt_8)Nope()\n}\n' > "$out_dir/unresolved.actx"
echo "=== unresolved (expect failure) ==="
if "$tool" "$out_dir/unresolved.actx" "$out_dir/unresolved$exe_suffix"; then
	echo "FAIL unresolved: expected link failure" >&2
	failed=1
fi

# A console that cannot be written to does not stop the compiler.
if [[ -e /dev/full ]]; then
	echo "=== console_full ==="
	if ! "$tool" "$tests_dir/if_else.actx" "$out_dir/console_full$exe_suffix" > /dev/full 2>&1; then
		echo "FAIL console_full: compile expected success" >&2
		failed=1
	fi
fi

exit "$failed"
