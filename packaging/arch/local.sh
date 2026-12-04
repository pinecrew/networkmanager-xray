# Sourced by packaging/arch/<pkgname>/PKGBUILD right after the matching
# packaging/aur/<pkgname>/PKGBUILD. Replaces the project's git source (always
# the first source entry there) with a copy of the working tree, uncommitted
# changes included, and leaves build(), check() and package() as they are.

_root="$(realpath "${startdir}/../../..")"
_deps=(); for _d in "${makedepends[@]}"; do [[ $_d == git ]] || _deps+=("$_d"); done
makedepends=("${_deps[@]}")
source=("${source[@]:1}")
sha256sums=("${sha256sums[@]:1}")

prepare() {
    rm -rf "${srcdir}/${_repo}"
    mkdir -p "${srcdir}/${_repo}"
    cp -r "${_root}"/{CMakeLists.txt,README.md,docs,shared,service,editor,plasma,data,po,tests} \
        "${srcdir}/${_repo}/"
}
