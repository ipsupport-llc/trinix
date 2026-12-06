# TNN(3)

## NAME

tnn, tnn_load, tnn_free, tnn_forward, tnn_dense, tnn_planes, tnn_requant, tnn_argmax, tlm_load - ternary neural networks in libc

## SYNOPSIS

    #include <tnn.h>

    int  tnn_load(struct tnn_model *m, const char *path);
    void tnn_free(struct tnn_model *m);
    long tnn_forward(const struct tnn_model *m, const long *x, long *logits);

    void tnn_planes(const long *x, long n, int planes, long *out);
    void tnn_dense(const struct tnn_layer *l, const long *planes, int np, long *acc);
    void tnn_requant(long *v, long n, long levels);
    long tnn_argmax(const long *v, long n);

    int  tlm_load(struct tnn_model *m, const char *path);

## DESCRIPTION

libtnn, part of libc, runs networks whose weights are ternary: each
weight is -1, 0 or +1, exactly one trit, so 27 weights fill a word
(weight i at trit i) and no quantization step stands between the
trained model and the machine. Arithmetic is integer and exact: the
host's reference gives the same logits.

A vector of n activations (integers) is split into trit planes: plane j
holds trit j of every element, 27 elements to a word. A dense layer is
then

    acc[r] = sum over j of 3^j * sum over w of TDOT(W[r][w], plane_j[w])

where one TDOT instruction (t_dot in tern(3)) does 27 multiply-adds.

- **tnn_load** reads a TNN1 model file into m: 0, or -1 with a message
  on standard error.
- **tnn_free** gives back its memory.
- **tnn_forward** runs the model on the input x (layer 0's cols values,
  0..levels): every layer but the last is followed by tnn_requant. It
  copies the last layer's outputs to logits (if not null) and returns
  their argmax, the class.
- **tnn_planes** splits n integers into planes trit planes of (n + 26)
  / 27 words each.
- **tnn_dense** computes acc for every row of the layer from the input
  given as planes.
- **tnn_requant** applies ReLU and rescales to 0..levels by the
  maximum, with integer rounding.
- **tnn_argmax** returns the index of the largest value (the first of
  equal ones).
- **tlm_load** loads a TLM1 file, a ternary language model in the
  style of LLaMA (TriLM): m->lm points at it, and the tlm_ functions of
  <tnn.h> run it (embedding, attention, MLP, head, sampling, the
  tokenizer, a KV cache with slots, matrix products on several harts:
  TRILM_THREADS threads, the number of harts by default).

## FILES

A TNN1 model is text, words separated by white space:

    TNN1 NAME
    levels L planes P
    layers N
    dense ROWS COLS WORDS
    W...                      (ROWS * WORDS packed words, row by row)
    dense ...                 (N layers; each one's COLS is the last one's ROWS)

WORDS is (COLS + 26) / 27; P (1 to 27) is the number of trit planes
for activations of 0..L (3^P > 2L); at most 16 layers.
/var/db/nn/digits.tnn is the digits network the tnn(1) command runs.

## EXAMPLES

    struct tnn_model m;
    long logits[10];
    if (tnn_load(&m, "/var/db/nn/digits.tnn") < 0) exit(1);
    long digit = tnn_forward(&m, pixels, logits);

## STANDARDS

trinix's own. On binary machines the TDOT is tern(3)'s C, exact and
slower. The training and conversion scripts run on the host (nn/ in
the source tree).

## SEE ALSO

tnn(1), trilm(1), tern(3), ternary(7)
