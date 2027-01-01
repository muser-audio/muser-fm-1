#!/bin/sh
# tools/publish.sh: site/ as it is (./build.sh && uv run tools/site.py) onto the branch gh-pages, which GitHub serves at https://fm-1.abig.fun.
# The branch is one commit, replaced each time: old films and firmware do not pile up in it
set -e
cd "$(dirname "$0")/.."
[ -s site/muser.fwsc ] && [ -s site/library.json ] || { echo "publish: no site/ yet"; exit 1; }
[ -z "$(git status --porcelain)" ] && git fetch -q origin main && git merge-base --is-ancestor HEAD origin/main || { echo "publish: commit and push main first: the page links to its source"; exit 1; }
[ site/muser.fwsc -nt firmware/app.c ] && cmp -s site/muser.fwsc firmware/build/muser.fwsc || { echo "publish: site/ is older than the firmware: ./build.sh && uv run tools/site.py"; exit 1; }
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
cp -R site/. "$WORK"
echo fm-1.abig.fun > "$WORK/CNAME"
touch "$WORK/.nojekyll"
NAME=$(git log -1 --format=%an) MAIL=$(git log -1 --format=%ae) FROM=$(git rev-parse --short HEAD) TO=$(git remote get-url origin)
cd "$WORK"
git init -q -b gh-pages
git add -A
git -c user.name="$NAME" -c user.email="$MAIL" commit -qm "The page, from $FROM"
git push -qf "$TO" gh-pages
echo "published $FROM"
