# ports/jq/check.sh - the jq port in trinix (tests/ports): a document
# with Cyrillic text and \u escapes printed back, -c, -r, -a and -S,
# filters on arrays and objects, numbers kept as written and computed,
# --arg and --argjson, -s over two files, stdin, and the errors: a bad
# document, a runtime error, a missing file, a regex builtin (no
# oniguruma). The input files are in check.d.
jq . doc.json
jq -c . doc.json
jq -r '.name, .esc, (.tags | join("-"))' doc.json
jq -c '[.people[] | select(.age >= 18) | .name], (.people | map(.age) | add)' doc.json
jq -c '.n | sort, map(. * 10), length' doc.json
jq -c 'keys, length, (.name | length), (.people | map(.name | length)), (.tags | keys)' doc.json
jq -a -c '.esc' doc.json
jq -a . escapes.json
jq -c 'length, utf8bytelength' escapes.json
printf '{"я": 1, "а": 2, "b": 3}' | jq -S -c .
printf '{"a": "ёлка"}\n' | jq -r .a
jq -c . numbers.json
jq -c 'map(. + 0)' numbers.json
jq -n -c '[0.1 + 0.2, 1 / 4, 2e3, 7 % 3]'
jq -n -c --arg who 'Ёжик' --argjson cfg '{"k": [1, 2], "ok": true}' \
    '{who: $who, len: ($who | length), k: $cfg.k, ok: $cfg.ok}, $ARGS.named.who'
jq -r -n --arg s 'Привет' '$s | @base64, (@base64 | @base64d)'
jq -c -s 'map(.["город"]), (map(.id) | add), length' a.json b.json
jq . bad.json 2>&1; echo "bad document: status $?"
jq -n --arg s 'Привет' '$s + 1' 2>&1; echo "runtime error: status $?"
jq . nosuch.json 2>&1; echo "missing file: status $?"
jq -n '"abc" | test("b")' 2>&1; echo "regex: status $?"
