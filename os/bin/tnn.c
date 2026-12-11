/* tnn - run a ternary network (libtnn, <tnn.h>) on a test set.
 *
 *   tnn MODEL TESTSET            accuracy, and whether every logit equals
 *                                the host's (nn/train_digits.py wrote both)
 *   tnn MODEL TESTSET -show N    draw test image N and what the model says
 *
 * TESTSET (TNNTEST): a header "TNNTEST n 784", then per image a line
 * "label host-prediction logits..." and a line of pixels, one character
 * per level ('0' + level). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>                     /* uptime */
#include <tnn.h>
#include <trinix.h>

static char line[4096];

int main(int argc, char **argv)
{
    struct tnn_model m;
    long n, npix, show = -1;
    if (argc < 3) {
        fprintf(stderr, "usage: tnn MODEL TESTSET [-show N]\n");
        return 2;
    }
    if (argc > 4 && !strcmp(argv[3], "-show")) show = atol(argv[4]);
    if (tnn_load(&m, argv[1]) < 0) return 1;
    FILE *f = fopen(argv[2], "r");
    if (!f || !fgets(line, sizeof line, f) || sscanf(line, "TNNTEST %ld %ld", &n, &npix) != 2 ||
        npix != m.layer[0].cols) {
        fprintf(stderr, "tnn: %s is not a test set for this model\n", argv[2]);
        return 1;
    }
    long nout = m.layer[m.nlayers - 1].rows;
    long *x = malloc(npix * sizeof(long)), *logits = malloc(nout * sizeof(long));
    long right = 0, agree = 0, done = 0, t0 = uptime();
    for (long i = 0; i < n; i++) {
        long label, host, hl[64];
        if (!fgets(line, sizeof line, f)) break;
        char *p = line;
        label = strtol(p, &p, 10);
        host = strtol(p, &p, 10);
        for (long k = 0; k < nout && k < 64; k++) hl[k] = strtol(p, &p, 10);
        if (!fgets(line, sizeof line, f)) break;
        for (long k = 0; k < npix; k++) x[k] = line[k] - '0';
        if (show >= 0 && i != show) continue;
        long pred = tnn_forward(&m, x, logits);
        int same = pred == host;
        for (long k = 0; k < nout && k < 64; k++) if (logits[k] != hl[k]) same = 0;
        right += pred == label;
        agree += same;
        done++;
        if (show >= 0) {
            static char *shade = " .:-=+*#%@";
            for (long r = 0; r < 28; r++) {
                for (long c = 0; c < 28; c++) {
                    char ch = shade[x[r * 28 + c] * 9 / m.levels];
                    putchar(ch);
                    putchar(ch);
                }
                putchar('\n');
            }
            printf("image %ld: label %ld, trinix says %ld (host: %ld)\nlogits:", i, label, pred, host);
            for (long k = 0; k < nout; k++) printf(" %ld", logits[k]);
            printf("\n");
            break;
        }
    }
    fclose(f);
    if (show < 0) {
        long ms = uptime() - t0;
        printf("%s: %ld images, accuracy %ld.%ld%% (%ld right)\n", m.name, done,
               done ? right * 100 / done : 0, done ? right * 1000 / done % 10 : 0, right);
        printf("logits equal to the host's: %ld/%ld\n", agree, done);
        printf("%ld ms, %ld ms per image\n", ms, done ? ms / done : 0);
    }
    tnn_free(&m);
    return agree == done ? 0 : 1;
}
