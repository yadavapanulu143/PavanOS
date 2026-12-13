#!/bin/bash
# Put the repository at the workspace root, where the OpenHands panel looks.
#
# The Cloud UI reads the Files tree, the Changes list and the commit log from
# the runtime workspace root (/workspace).  A conversation whose working_dir is
# a subdirectory (/workspace/project) leaves that root without a .git, so the
# panel shows nothing.  This script moves a nested checkout up to the root and
# keeps the old path usable as a symlink to a scratch directory outside the
# worktree, so the conversation's shell keeps a valid working directory and the
# panel does not list every file twice.
#
# Idempotent: does nothing when the root already holds the repository.
set -u

ROOT=${WORKSPACE_ROOT:-/workspace}
SCRATCH=${WORKSPACE_CWD_TARGET:-/tmp/pavanos-cwd}

if [ -d "$ROOT/.git" ]; then
    echo "layout ok: $ROOT is the repository root"
    exit 0
fi

# Find a single nested checkout directly under the root.
nested=()
for entry in "$ROOT"/* "$ROOT"/.[!.]*; do
    [ -e "$entry" ] || continue
    [ -L "$entry" ] && continue
    [ -d "$entry/.git" ] && nested+=("$entry")
done

if [ ${#nested[@]} -eq 0 ]; then
    echo "no repository under $ROOT: clone or init one first" >&2
    exit 1
fi

if [ ${#nested[@]} -gt 1 ]; then
    printf 'several repositories under %s: %s\n' "$ROOT" "${nested[*]}" >&2
    exit 1
fi

repo=${nested[0]}
name=$(basename "$repo")
echo "moving $repo/* to $ROOT"

shopt -s dotglob nullglob
for entry in "$repo"/*; do
    target="$ROOT/$(basename "$entry")"
    if [ -e "$target" ] || [ -L "$target" ]; then
        echo "refusing to overwrite $target" >&2
        exit 1
    fi
    mv "$entry" "$ROOT/"
done
shopt -u dotglob nullglob

rmdir "$repo"
mkdir -p "$SCRATCH"
ln -s "$SCRATCH" "$ROOT/$name"

if [ -f "$ROOT/.git/info/exclude" ] && ! grep -qxF "$name" "$ROOT/.git/info/exclude"; then
    printf '%s\n' "$name" >> "$ROOT/.git/info/exclude"
fi

echo "layout fixed: $ROOT is the repository root, $ROOT/$name -> $SCRATCH"
git -C "$ROOT" status --short
