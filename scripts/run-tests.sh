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

mkdir -p "$out_dir"

exe_suffix=""
case "$tool" in
	*.exe|*.EXE) exe_suffix=.exe ;;
esac

# These programs compile and return 0 on every supported host.
run_ok=(
	const_ptr
	const_ptr_binding
	defer
	destructors
	float_impl
	index_field
	inheritance
	lang_features
	move
	not_op
	operator_override
	switch
)

# These programs are rejected at compile time on every supported host.
compile_fail=(
	alias_bad_file
	alias_bad_local
	alias_bad_prim
	extra_class_parent
	move_copy_error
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
	src="$tests_dir/$name.arc"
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
	src="$tests_dir/$name.arc"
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

exit "$failed"
