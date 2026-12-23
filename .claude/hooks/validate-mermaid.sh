#!/usr/bin/env bash
# PostToolUse hook: validates Mermaid diagrams with mmdc after Write or Edit.
#   *.mmd  the whole file is one diagram
#   *.md   every ```mermaid fenced block is validated on its own
# Exit 2 sends stderr as feedback to Claude so it can fix syntax errors.

INPUT=$(cat)
FILE=$(echo "$INPUT" | jq -r '.tool_input.file_path // empty')

[[ "$FILE" == *.mmd || "$FILE" == *.md ]] || exit 0
[[ -f "$FILE" ]] || exit 0

# Skip if mmdc not installed
if ! command -v mmdc &>/dev/null; then
  exit 0
fi

WORK=$(mktemp -d /tmp/mmd_validate_XXXXXX)
trap 'rm -rf "$WORK"' EXIT

# render DIAGRAM LABEL: print LABEL and the mmdc error, return 1 on failure
render() {
  local err
  if ! err=$(mmdc -i "$1" -o "$WORK/out.svg" 2>&1); then
    echo "Mermaid syntax error in $2:" >&2
    # keep the parse error, drop mmdc's progress line and JS stack trace
    echo "$err" | grep -v -e '^Generating' -e '^[[:space:]]*at ' \
      -e 'parseError (' >&2
    return 1
  fi
  return 0
}

if [[ "$FILE" == *.mmd ]]; then
  render "$FILE" "$FILE" || exit 2
  exit 0
fi

# Split each ```mermaid block of the Markdown file into block_N.mmd and
# record the file line where its diagram starts (the line after the fence).
awk -v dir="$WORK" '
  /^[ \t]*```[ \t]*mermaid[ \t]*$/ { n++; out = dir "/block_" n ".mmd";
                                     print NR + 1 > (dir "/start_" n);
                                     inblock = 1; next }
  inblock && /^[ \t]*```[ \t]*$/   { inblock = 0; close(out); next }
  inblock                          { print > out }
' "$FILE"

STATUS=0
for block in "$WORK"/block_*.mmd; do
  [[ -e "$block" ]] || break
  n=${block##*/block_}
  n=${n%.mmd}
  start=$(cat "$WORK/start_$n")
  # mmdc reports lines relative to the block: line 1 is file line $start
  render "$block" "$FILE (mermaid block $n, starting at line $start)" \
    || STATUS=2
done

exit $STATUS
