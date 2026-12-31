#!/usr/bin/env bash
# release.sh: puts the packages in dist/ in the release "latest" on GitHub, in place of those that are there. Only for the
# automatic builds, see .github/workflows/build.yml.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
: "${GITHUB_ACTIONS:?This is only for the automatic builds}" "${GITHUB_REPOSITORY:?}" "${GITHUB_SHA:?}"
export GH_REPO="$GITHUB_REPOSITORY"

NOTES="Built from the newest commit on \`main\`, $(TZ=UTC git log -1 --date=format-local:%Y-%m-%d --format='%cd (%h)'): $(git log -1 --format=%s)"

# What is in it, for the programs that look for a newer one, see src/updater.h
entry() { # <system> <file>
    if [ -f "dist/$2" ]; then
        echo "${COMMA:-}\"$1\": {\"name\": \"$2\", \"size\": $(stat -c %s "dist/$2"), \"sha256\": \"$(sha256sum "dist/$2" | cut -d' ' -f1)\"}"
    fi
}
list() {
    echo "{\"version\": \"$(TZ=UTC git log -1 --date=format-local:%Y-%m-%d --format='%cd (%h)')\", \"time\": $(git log -1 --format=%ct), \"files\": {"
    entry linux-x86_64 RepoWatch-x86_64.AppImage
    COMMA=', ' entry windows RepoWatch-win64.zip
    COMMA=', ' entry macos RepoWatch-macos.dmg
    echo '}}'
}
if [ "${1:-}" = --list ]; then # Only shows it
    list
    exit
fi
REFS="repos/$GITHUB_REPOSITORY/git/refs"

# The tag shows which commit the packages are from
if gh api "$REFS/tags/latest" --silent 2>/dev/null; then
    gh api --method PATCH "$REFS/tags/latest" -f sha="$GITHUB_SHA" -F force=true --silent
else
    gh api --method POST "$REFS" -f ref=refs/tags/latest -f sha="$GITHUB_SHA" --silent
fi
if gh release view latest >/dev/null 2>&1; then
    gh release delete-asset latest release.json --yes 2>/dev/null || true # It does not fit to packages that are replaced one by one
    gh release upload latest dist/* --clobber
    list > dist/release.json # Not before its packages are there
    gh release upload latest dist/release.json --clobber
    gh release edit latest --title "Latest build" --notes "$NOTES"
else
    list > dist/release.json
    gh release create latest dist/* --title "Latest build" --notes "$NOTES"
fi

# Packages of an earlier commit, when one system did not build this time
gh release view latest --json assets --jq '.assets[].name' | while read -r name; do
    [ -f "dist/$name" ] || gh release delete-asset latest "$name" --yes
done
