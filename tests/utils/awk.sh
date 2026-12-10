# tests/utils/awk.sh DIR - awk programs over DIR/data.txt, for the utils
# suite: run by sh in trinix with the awk package, and on the host with
# the host's build of ports/awk ($AWK); every line must be the same.
# Each test prints "== NAME", what it wrote, and its exit status.
A=${AWK:-awk}
d=${1:-.}
t() { n=$1; shift; echo "== $n"; "$@" 2>&1; echo "status $?"; }

t print $A '{ print NR, NF, $1, $NF }' $d/data.txt
t sum $A '$3 > 0 { s += $3; n++ } END { print s, n, s / n; printf "%.3f|%5d|%-6s|%x|%o|%e|%c\n", s / n, n, "ab", 255, 8, 12345.678, 65 }' $d/data.txt
t ofs $A 'BEGIN { OFS = "-"; ORS = ";\n" } { $2 = $2 * 2; print $1, $2 }' $d/data.txt
t fs $A -F, '{ print $2 "|" $1 }' - <<'EOF'
a,b,c
одна,дві,три
EOF
t fsregex $A -F '[0-9]+' '{ print NF ":" $1 ":" $2 }' - <<'EOF'
ab12cd345ef
x9y
EOF
t regex $A '/^[a-c]/ && !/Kyiv/ { print NR ": " $1 }' $d/data.txt
t cyrillic $A '$4 ~ /^[А-Я][а-я]+$/ { print $4, length($4), substr($4, 2, 3), index($4, "р"), toupper($4), tolower($4) }' $d/data.txt
t match $A 'BEGIN { s = "xxabbbcyyабвв"; print match(s, /ab+c/), RSTART, RLENGTH; print match(s, /бв+/), RSTART, RLENGTH }'
t subs $A 'BEGIN { s = "banana"; print gsub(/an/, "[&]", s), s; t = "привет мир"; sub(/мир/, "світ", t); print t; u = "a.b.c"; gsub(/\./, "\\\\", u); print u }'
t split $A 'BEGIN { n = split("a:b::c", p, ":"); for (i = 1; i <= n; i++) printf "%d=%s ", i, p[i]; print n; n = split("один два  три", q); print n, q[3] }'
t arrays $A '{ for (i = 1; i <= NF; i++) if ($i ~ /^[0-9]+$/) c[length($i)]++ }
    END { n = 0; for (k in c) keys[++n] = k
          for (i = 2; i <= n; i++) for (j = i; j > 1 && keys[j - 1] + 0 > keys[j] + 0; j--) { x = keys[j]; keys[j] = keys[j - 1]; keys[j - 1] = x }
          for (i = 1; i <= n; i++) print keys[i], c[keys[i]]
          delete c[2]; print (2 in c), (3 in c), length(c) }' $d/data.txt
t multi $A 'BEGIN { a[1, "x"] = 5; for (k in a) { split(k, p, SUBSEP); print p[1], p[2], a[k] } }'
t func $A 'function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2) }
    function fill(arr, n,   i) { for (i = 1; i <= n; i++) arr[i] = i * i; return n }
    BEGIN { print fib(15); fill(sq, 5); print sq[5], i "" }'
t math $A 'BEGIN { printf "%.4f %.4f %.4f %.4f %.4f %.4f\n", sqrt(2), exp(1), log(10), sin(1), cos(1), atan2(1, 1) * 4; print int(-3.7), int(3.7), 7 % 3, -7 % 3, 2 ^ 10, 2 ** 3 ** 2; print 1e6, 1e-4, 100000 * 100000, 0.1 + 0.2 }'
t compare $A 'BEGIN { print ("10" < "9"), (10 < 9), ("abc" < "abd"), ("а" < "б"), (x == 0), (x == "") }
    { print ($2 < 30 ? "young" : "old"), ($3 == $3 + 0) }' $d/data.txt
t vars $A -v pre=">>" '{ print pre, $1, post }' post="<<" $d/data.txt
t fnr $A 'FNR == 1 { print (FILENAME == "-" ? "stdin" : "file"), NR, FNR }' $d/data.txt - <<'EOF'
x
EOF
t paragraph $A 'BEGIN { RS = "" } { print NR ": " $1 " .. " $NF }' $d/data.txt
t getline $A 'BEGIN { while ((getline line < ARGV[1]) > 0) n++; close(ARGV[1]); print n, line
    "echo from-a-pipe" | getline p; print p
    print "piped" | "cat"; close("cat"); system("echo from-system") }' $d/data.txt
t printf $A 'BEGIN { printf "[%5s][%-5s][%.2s][%5.1f][%05d][%+d][%i][%%]\n", "мир", "ab", "привет", 3.14159, 42, 7, 9 }'
t exit $A 'NR == 3 { exit 4 } { print } END { print "end" }' $d/data.txt
t error $A 'BEGIN { print 1 / 0 }'
t uninit $A 'BEGIN { print length(z), z + 0, "[" z "]"; n = "3x" + 0; print n }'
t unicode $A 'BEGIN { print "Живи", length("Ж") }'
t mathdomain $A 'BEGIN { print sqrt(-1); print log(-1); print (-8) ^ (1 / 3); print sqrt(4) }'
t mathrange $A 'BEGIN { print log(0); print exp(1e30); print exp(-1e30); print 0 ^ -1; print exp(0) }'
t classes $A '/^[[:alpha:]]+$/ { print "alpha", $0 } /^[[:punct:]]$/ { print "punct", $0 }' - <<'X'
abc
жук
€
Z
;
X
