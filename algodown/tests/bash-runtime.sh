#!/usr/bin/env bash
# The Bash runtime by itself: the values that a module for one version of Bash could get wrong, and the choice of the
# modules. Name the Bash to test: `/bin/bash algodown/tests/bash-runtime.sh`. The files are copied first, so the test can
# put modules of its own beside them.
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-bash.XXXXXXXX") || exit 1
trap 'rm -rf "$work"' EXIT
runtime=${BASH_SOURCE[0]%/*}
[[ $runtime == "${BASH_SOURCE[0]}" ]] && runtime=.
mkdir "$work/café files"
cp "$runtime"/../languages/bash/runtime/* "$work/café files/"
source "$work/café files/mdc.sh"

# mawk, the awk of Debian and Ubuntu, refuses a parameter with the name of a function. Other awks accept it.
clashes=$(awk '/^function / { name = $2; sub(/\(.*/, "", name); names[name] = 1
               list = $0; sub(/^[^(]*\(/, "", list); sub(/\).*/, "", list); lists[name] = list }
    END { for (f in lists) { n = split(lists[f], part, /[ ,]+/)
          for (i = 1; i <= n; ++i) if (part[i] in names) print f "(" part[i] ")" } }' "$work/café files/mdc_float.awk")
[[ -z $clashes ]] || { printf 'mdc_float.awk: a parameter has the name of a function: %s\n' "$clashes" >&2; exit 1; }

expect() {   # expect NAME WANTED GOT
  [[ $3 == "$2" ]] && return
  printf '%s on Bash %s: expected [%s], got [%s]\n' "$1" "$BASH_VERSION" "$2" "$3" >&2
  exit 1
}

# Keys that mean something to the shell, that differ in one byte, or that look like another key's name.
keys=('s' 's ' 's  ' 's]' 's[' 's[0]' 's@' 's*' 's$x' 's$(exit 3)' 's`exit 3`' "s'" 's"' 's\' 's\\' 's;' 's&' 's!'
  's_' 's__' 's_32_' 's 32 ' 'sa b' 'sa_b' 'sa-b' 'sA' 'sa' 'sé' 'sè' 'sÉ' 's日' 's本' 's😀' 's😁' $'s\n' $'s\t'
  $'s\001' $'s\177' 'i1' 'i-1' 's1' 's-1' 'f1.0' 'b1' 'n' 'eColor.RED' 'eColor_RED')
mdc_dict
d=$REPLY
mdc_dict
other=$REPLY
for i in "${!keys[@]}"; do mdc_set_key "$d" "${keys[i]}" "i$i"; done
mdc_len "$d"
expect 'dict size' "i${#keys[@]}" "$REPLY"
for i in "${!keys[@]}"; do
  mdc_get_key "$d" "${keys[i]}"
  expect "key ${keys[i]}" "i$i" "$REPLY"
  mdc_has_key "$other" "${keys[i]}" && expect "key ${keys[i]} in another dict" no yes
done
mdc_copy "$d"
copy=$REPLY
mdc_eq "$d" "$copy" || expect 'copy of a dict' equal different
for i in "${!keys[@]}"; do
  mdc_dict_pop "$d" "${keys[i]}"
  expect "pop ${keys[i]}" "i$i" "$REPLY"
  mdc_has_key "$d" "${keys[i]}" && expect "popped ${keys[i]}" absent present
done
mdc_len "$d"
expect 'emptied dict' i0 "$REPLY"
mdc_clear "$copy"
mdc_has_key "$copy" sa && expect 'cleared dict' absent present
mdc_set_key "$copy" sa i7
mdc_repr "$copy"
expect 'dict after clear' "s{'a': 7}" "$REPLY"
mdc_set "${keys[@]}" "${keys[@]}"
mdc_len "$REPLY"
expect 'set size' "i${#keys[@]}" "$REPLY"

# Lists: empty ones, empty items, items that a careless expansion would split or match against files.
mdc_list
l=$REPLY
for x in 's' 's*' 's a  b ' 's$HOME' $'s\n'; do mdc_append "$l" "$x"; done
mdc_insert "$l" i1 's?'
mdc_reverse "$l"
mdc_repr "$l"
expect 'list' "s['\\n', '\$HOME', ' a  b ', '*', '?', '']" "$REPLY"
mdc_pop "$l"
mdc_pop "$l" i0
expect 'pop' $'s\n' "$REPLY"
mdc_slice "$l" i1 i-1
mdc_str_join 's|' "$REPLY"
expect 'slice' 's a  b |*' "$REPLY"
mdc_list; mdc_repr "$REPLY"
expect 'empty list' 's[]' "$REPLY"

# Text: what a replacement could read as a pattern, and capital letters outside ASCII.
mdc_str_replace 'sa.b.c' s. 's&\&"'\''$x'
expect 'replace' 'sa&\&"'\''$xb&\&"'\''$xc' "$REPLY"
mdc_repr $'sit\'s "\\"\n'
expect 'repr' $'s\'it\\\'s "\\\\"\\n\'' "$REPLY"
mdc_str_upper 'saz é ñ ÿ ω ж 日 1ß'
expect 'upper' 'sAZ É Ñ Ÿ Ω Ж 日 1ß' "$REPLY"
mdc_str_lower 'sAZ É Ñ Ÿ Ω Ж 日 1'
expect 'lower' 'saz é ñ ÿ ω ж 日 1' "$REPLY"

# Objects, enums and function values.
mdc_record P
P.mdc_str() { REPLY="sP(${MDC_OBJ[MDC_${1}_x]:1})"; }
P.mdc_eq() { mdc_eq "${MDC_OBJ[MDC_${1}_x]}" "${MDC_OBJ[MDC_${2}_x]}"; }
h1=i5 x=i6                       # names a program may use
for i in 1 2 1; do
  mdc_new P x y
  p[i]=$REPLY
  MDC_OBJ[MDC_${REPLY}_x]=i$i
  MDC_OBJ[MDC_${REPLY}_y]=s$i
done
expect 'field' 'i1 s2' "${MDC_OBJ[MDC_${p[1]}_x]} ${MDC_OBJ[MDC_${p[2]}_y]}"
mdc_dict "${p[1]}" sone "${p[2]}" stwo
mdc_new P x y
MDC_OBJ[MDC_${REPLY}_x]=i2
mdc_get_key "$(printf %s "h$((MDC_N - 1))")" "$REPLY"
expect 'record as a key' stwo "$REPLY"
mdc_enum A_ B 1
mdc_enum A _B 2
mdc_enum_value eA_.B
expect 'enum' i1 "$REPLY"
mdc_enum_value eA._B
expect 'enum' i2 "$REPLY"
add() { REPLY=i$((${1:1} + ${MDC_OBJ[MDC_${MDC_CLO}_n]:1})); }
mdc_fn add n
f=$REPLY
MDC_OBJ[MDC_${f}_n]=i40
mdc_call "$f" i2
expect 'function value' i42 "$REPLY"

# The float helper, twice: it stays open between calls.
mdc_f + f0.1 f0.2
mdc_f '*' "$REPLY" i2
expect 'floats' f0.6000000000000001 "$REPLY"

# The modules for a version: those that are not newer, oldest first. A module for a later version is one more file.
: > "$MDC_DIR/mdc_bash_9_2.sh"
: > "$MDC_DIR/mdc_bash_9_10.sh"
: > "$MDC_DIR/mdc_bash_notes.sh"
while read -r major minor wanted; do
  _mdc_modules "$major" "$minor"
  got=
  for file in "${MDC_MODULES[@]}"; do file=${file##*/mdc_bash_}; got+="${got:+ }${file%.sh}"; done
  expect "modules for $major.$minor" "$wanted" "$got"
done <<'END'
3 1
3 2 3_2
4 1 3_2
4 2 3_2 4_2
4 4 3_2 4_2
5 3 3_2 4_2
9 1 3_2 4_2
9 2 3_2 4_2 9_2
9 9 3_2 4_2 9_2
10 0 3_2 4_2 9_2 9_10
END

# A module for exactly the Bash that runs this changes one function; the core and the other modules are as they were.
own=$MDC_DIR/mdc_bash_${BASH_VERSINFO[0]}_${BASH_VERSINFO[1]}.sh
printf '\n%s\n' '_mdc_upper() { REPLY=mine; }' >> "$own"
got=$("$BASH" -c 'source "$1"; mdc_str_upper sa; mdc_print "$REPLY"; mdc_str_lower sA; mdc_print "$REPLY"' - "$MDC_DIR/mdc.sh")
expect 'a module for this version' $'mine\na' "$got"

printf 'Bash %s runtime checks passed.\n' "$BASH_VERSION"
