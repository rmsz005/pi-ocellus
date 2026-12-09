#!/bin/sh
# The CI pipeline, run here instead of on GitHub (maintainer, 2026-10-10: local CI
# first; .github/workflows/ci.yml is manual-only). Same jobs as ci.yml, run in
# parallel; each job's output goes to .ci/<job>.log.
#
#   scripts/ci.sh              every job
#   scripts/ci.sh test-g++     only those jobs (commits test-g++ test-clang++ build ocellusctl shell)
#
# Commit messages are checked from origin/main to HEAD (just HEAD when they
# match). build needs Docker and the sysroot (made once with make sysroot-debs).
set -eu
# Only this repository is built: a go.work file in a parent folder is ignored.
export GOWORK=off
cd "$(dirname "$0")/.."
VERSION=${VERSION:-dev-$(git rev-parse HEAD)}

commits() {
	base=$(git rev-parse -q --verify origin/main || true)
	if [ -z "$base" ] || [ "$base" = "$(git rev-parse HEAD)" ] || ! git merge-base --is-ancestor "$base" HEAD; then
		base=HEAD~1
	fi
	tools/check-commit-msg.sh --range "$base..HEAD"
}
test_gxx() { make -s test TEST_CXX=g++; }
test_clangxx() { make -s test TEST_CXX=clang++; }
build() {
	[ -f .sysroot/MANIFEST ] || make -s sysroot-debs
	grep -E '^(libcamera0|libjpeg62-turbo |libc6 |libstdc\+\+6 )' .sysroot/MANIFEST
	make -s build VERSION="$VERSION"
	file ocellus | grep -q 'ELF 32-bit LSB pie executable, ARM, EABI5.*interpreter /lib/ld-linux-armhf.so.3' || { file ocellus; return 1; }
	attrs=$(readelf -A ocellus)
	echo "$attrs" | grep -Eq 'Tag_CPU_arch: v6(KZ)?$' # no ARMv7 code
	echo "$attrs" | grep -q 'Tag_FP_arch: VFPv2'
	echo "$attrs" | grep -q 'Tag_ABI_VFP_args: VFP registers'
	cp ocellus ocellus-linux-armv6
}
ocellusctl() {
	test -z "$(gofmt -l tools)"
	go vet ./...
	GOOS=linux GOARCH=arm GOARM=6 CGO_ENABLED=0 go build -o /dev/null ./tools/ocellusctl
}

shellscripts() {
	for f in deploy/pi/install.sh scripts/ci.sh tools/release.sh; do sh -n "$f"; done
	if command -v shellcheck >/dev/null; then shellcheck -s sh deploy/pi/install.sh; else echo "shellcheck not installed: skipped"; fi
}

jobs=${*:-commits test-g++ test-clang++ build ocellusctl shell}
mkdir -p .ci
pids=""
for j in $jobs; do
	case $j in
	commits | build | ocellusctl) fn=$j ;;
	shell) fn=shellscripts ;;
	test-g++) fn=test_gxx ;;
	test-clang++) fn=test_clangxx ;;
	*) echo "ci: unknown job $j" >&2; exit 2 ;;
	esac
	( $fn >".ci/$j.log" 2>&1 ) &
	pids="$pids $!:$j"
done
status=0
for p in $pids; do
	if wait "${p%%:*}"; then echo "ok    ${p#*:}"; else echo "FAIL  ${p#*:}  (.ci/${p#*:}.log)"; tail -n 15 ".ci/${p#*:}.log" | sed 's/^/      /'; status=1; fi
done
exit $status
