# Neural networks

A ternary weight is one trit, and the machine has an instruction for
them: TDOT multiplies 27 pairs of trits and adds them up at once. A
network trained with ternary weights runs on trinix as it is, with no
quantization step and exact integer arithmetic. The weights and test
data are in /var/db/nn (data, outside the base trees); the programs that
run them are part of the base, in /usr/share/nn and /usr/bin.

The model files hold trits packed 27 to a word. On trivm a file
holds a word's 3 trytes and TDOT does the work; on riscv64 the same
model is installed as its byte form (8 bytes of BCT a word, the form
the converter writes on the host), libtnn computes through
`<tern.h>`'s exact emulation, and the tokens and logits are the
same -- far more slowly, which is the point of the comparison. The
suites rv64trilm and rv64tlz check it there.

## A network that reads digits

    tnn /var/db/nn/digits.tnn /var/db/nn/digits-test.txt          # accuracy on the test set
    tnn /var/db/nn/digits.tnn /var/db/nn/digits-test.txt -show 3  # draw one digit and the answer

The same in Tryton: `tnn` is a Tryton module (docs/TRYTON-TNN.md).

## TriLM 99M, a language model

TriLM 99M (SpectraSuite by Nolano.ai, Apache 2.0) is a LLaMA-style
model trained with ternary weights. Its generation loop is written in
Tryton:

    ty /usr/share/nn/trilm.ty                              # "Once upon a time..." by default
    echo 'A ternary computer is' | ty /usr/share/nn/trilm.ty
    printf '#temp=0\n#n=40\nOnce upon a time\n' | ty /usr/share/nn/trilm.ty
    trilm -n 8 A ternary computer is                    # the same in C

The text is drawn at random (temperature 0.8, `#temp=800`): each run
writes something new and prints the seed at the end, and `#seed=N`
writes the same text again. `#temp=0` always takes the most likely
token, so the same prompt gives the same text; the tests use that.

The model itself (139 MB) is not on a new disk. Run trilm.ty on a
terminal and it offers to download it from Hugging Face when the disk
has room (`./trinix.sh --disk 59049` makes room on an older, smaller
disk). On the host, `make trilm` downloads and converts it, and the
next `./trinix.sh` installs it.

The tokens and logits are the same as the host reference's, checked by
the suite trilm.

## An OpenAI-compatible server

    ty /usr/share/nn/serve.ty 8000

serves TriLM behind `GET /v1/models`, `POST /v1/completions` and
`/v1/chat/completions` (streaming too). From the host, with
`./trinix.sh -N 8000:8000`:

    curl http://127.0.0.1:8000/v1/completions -d '{"prompt": "Once upon a time", "max_tokens": 16}'

How the models are made and converted is in nn/README.md.
