# EVAL on race workers, in a program that has pod.
#
# Every EVAL used to move the program's $=pod out of the interpreter, put its
# own unit's pod in, and move the program's back when it returned. That pod is
# one list shared by every thread, so two workers EVALing at once moved the
# same buffer and both freed it: "pointer being freed was not allocated", on
# about one run in six of a brute-force search that EVALed 5000 expressions on
# four workers. The pod a running EVAL sees is now its own thread's.
#
# The declarator comments below are what make the program's pod non-empty;
# without them there was no buffer to free twice.

#| The square, by EVAL.
sub sq(Int $n) {      #= the number to square
    use MONKEY-SEE-NO-EVAL;
    EVAL "$n * $n"
}

my $N = (@*ARGS[0] // 20000).Int;
my $sum = (^$N).race(:degree(8), :batch(16)).map({ sq($_) }).sum;
my $want = [+] (^$N).map(* ** 2);
say "sum: $sum";
# an EVAL sees its own unit's pod, and the program's comes back after it
my $inner = EVAL "=begin pod\ninner\n=end pod\n\$=pod.elems";
say 'PASS' if $sum == $want && $inner == 1 && $=pod.elems == 1;
