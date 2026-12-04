#ifndef _TNN_H
#define _TNN_H
/* tnn.h - a ternary neural-network runtime (os/lib/tnn.c).
 *
 * Weights are ternary {-1, 0, +1}, 27 to a word: a word's trits are 27
 * weights, weight i at trit i. Activations are integers; a vector is
 * split into balanced-ternary trit planes (plane j holds trit j of every
 * element, 27 elements to a word), and a dense layer is
 *
 *     acc[r] = sum_j 3^j * sum_w TDOT(W[r][w], plane_j[w])
 *
 * which is exact: one TDOT instruction does 27 multiply-adds.
 * Model files are TNN1 text (nn/train_digits.py writes them). */

#define TNN_MAXLAYERS 16

struct tnn_layer {
    long rows, cols, words;            /* words = (cols + 26) / 27 per row */
    long *w;                           /* rows * words packed weights */
};

struct tlm;

struct tnn_model {
    struct tlm *lm;                    /* a TLM1 language model (below), or 0 */
    char name[64];
    long levels;                       /* activations are 0..levels between layers */
    int planes;                        /* trit planes per activation (3^planes > 2*levels) */
    int nlayers;
    struct tnn_layer layer[TNN_MAXLAYERS];
};

int  tnn_load(struct tnn_model *m, const char *path);     /* 0, or -1 with a message */
void tnn_free(struct tnn_model *m);
/* n integers -> planes trit planes of (n + 26) / 27 words each */
void tnn_planes(const long *x, long n, int planes, long *out);
/* acc[r] = row r of the layer . the vector given as trit planes */
void tnn_dense(const struct tnn_layer *l, const long *planes, int np, long *acc);
/* ReLU, then rescale to 0..levels by the maximum (integer rounding) */
void tnn_requant(long *v, long n, long levels);
long tnn_argmax(const long *v, long n);
/* the whole model on input x (levels); logits of the last layer; the argmax */
long tnn_forward(const struct tnn_model *m, const long *x, long *logits);

/* ---- TLM1: a ternary LLaMA-style language model (os/lib/tlm.c,
 * nn/README.md). Ternary matrices are packed 27 trits per word
 * with a scale per matrix; activations are quantized per token to
 * -qmax..qmax and split into trit planes; everything else is integer
 * fixed point, so the host's reference (nn/trilm/tlm.py) gives the same
 * logits. The model keeps its state: the residual x, the KV cache and
 * the logits of the last head(). The KV cache has slots (sequences of
 * their own, tlm_slots); kc and vc point at the current one. */
#define TLM_MAGIC 4782974L             /* 3^14 + 5, the first word of the file */

/* w is the packed weights (27 trits a word). On a byte machine the
 * loader instead reads the BCT bytes straight to t8, one signed char
 * a trit (rows * cols), and w stays 0: a plain multiply-add over t8
 * is the same exact sum as the TDOT planes, without splitting every
 * word into trits for every token (<tern.h> stays the definition,
 * and the packed kernels the fallback). hq below is the head's. */
struct tlm_mat { long m, e, rows, cols, words; long *w; signed char *t8; };
struct tlm_layer { long g1e, g2e; long *g1, *g2; struct tlm_mat mat[7]; };   /* q k v o gate up down */

struct tlm {
    long dim, nlayers, nheads, hdim, ffn, vocab, ctx, aplanes, hplanes, nexp, eos, ntok, nmerge, qmax;
    long off_emb, erow;
    int fd;
    long *eh, *el, *cos, *sin;         /* exp(-k), exp(-j/729); RoPE, ctx x hdim/2 */
    struct tlm_layer *layer;
    long gfe, *gf;                     /* the final norm */
    long *htf, *hw;                    /* head: row scales; hplanes x vocab x words */
    signed char *hq;                   /* on a byte machine: the head unpacked, vocab x dim values */
    long *kc, *vc;                     /* KV cache of the current slot: nlayers x ctx x dim */
    long nslots, slot, ctx0, fit;      /* slots; the current one; the file's ctx; slots in kc0 */
    long *kc0, *vc0, *kx, *vx, *sutf;  /* the cache of load(); more slots; each slot's UTF-8 state */
    long *x, *logits;
    long *q8, *pl, *acc, *t1, *t2, *t3, *sc;   /* scratch */
    /* the tokenizer (os/lib/tlmtok.c) */
    long *toff, *mg, *mh, mhsize, nadded, *added, byteid[256], cp, need;
    unsigned char *tbytes, *ccls;      /* token bytes (0..255); character classes (0..3) */
};

/* A TLM1 file is a stream of 27-trit words. In a trivm file a word
 * is its 3 trytes, as tfs put stores the host file; in a byte
 * machine's file a word is 8 bytes of BCT (2 bits a trit, little
 * endian), the form nn/trilm/convert.py writes on the host and tfs
 * stores unchanged on a binary TFS. The words, and so every logit,
 * are the same either way; TLM_WBYTES is a word's size in the file
 * on this machine, for lseek. */
#ifdef __trivm__
#define TLM_WBYTES 3
#else
#define TLM_WBYTES 8
#endif
int  tlm_rdw(int fd, long *p, long words);               /* words from fd in this machine's form; -1 short */
long tlm_tryte(long w, int k);                           /* tryte k (0..2) of word w, its balanced 9-trit field */

/* load a TLM1 file into m (m->lm set); 0, or -1 with a message */
int  tlm_load(struct tnn_model *m, const char *path);
int  tlm_embed(struct tlm *t, long tok);                 /* x = the token's embedding; -1 on a read error */
void tlm_attn(struct tlm *t, long l, long pos);          /* x += attention of layer l at position pos */
void tlm_mlp(struct tlm *t, long l);                     /* x += the SwiGLU MLP of layer l */
long tlm_head(struct tlm *t);                            /* logits of x; their argmax */
long tlm_sample(struct tlm *t, long temp, long rnd);     /* temp in 1/1000; <= 0: argmax */
/* the CDF of the last logits for arithmetic coding (tlz): an integer
 * softmax, freq[i] = 1 + exp(-(lmax - l[i])) * 3^14 / S with S the sum
 * of the exps (tlm_sample's exp at temperature 1), so every token has
 * freq >= 1 and vocab <= total <= vocab + 3^14 */
void tlm_cdf(struct tlm *t, long tok, long *out);        /* out: cum, freq, total of tok */
void tlm_findcdf(struct tlm *t, long cum, long *out);    /* out: tok, cum, freq, total holding cum */
long tlm_totalfreq(struct tlm *t);                       /* the total tlm_cdf gives */
long tlm_modelid(struct tlm *t);                         /* a fingerprint of the loaded model, 0..3^20-1 */
/* the dense kernel: acc[r] = row r of w (rows x nw packed) . the vector
 * given as np interleaved trit planes (pl[c * np + j]: plane j, word c) */
void tlm_dense(const long *w, long rows, long nw, const long *pl, int np, long *acc);
void tlm_planes(const long *q, long n, int np, long *pl);
/* the matrix products on several threads (os/lib/tlmpar.c): tlm_load
 * makes the pool, TRILM_THREADS threads (the number of harts by default) */
void tlm_threads(void);
long tlm_nthreads(void);                                 /* at most TLM_MAXT */
#define TLM_MAXT 8
/* fn(a, k, r0, r1) for the rows r0..r1-1 of part k, the parts split
 * between the threads, in the order of their rows */
void tlm_par(void (*fn)(void *a, int k, long r0, long r1), void *a, long rows);
long tlm_encode(struct tlm *t, const char *s, long *out, long max);   /* token ids; their number */
long tlm_piece(struct tlm *t, long tok, char *out);      /* the token's text (UTF-8 state kept); its length */
/* the KV cache as n slots of ctx positions (ctx <= the file's), slot 0
 * current, all empty; 0, or -1 when out of memory (then no slots) */
int  tlm_slots(struct tlm *t, long n, long ctx);
void tlm_use_slot(struct tlm *t, long i);                /* attn and piece use slot i (0 <= i < nslots) */
#endif
