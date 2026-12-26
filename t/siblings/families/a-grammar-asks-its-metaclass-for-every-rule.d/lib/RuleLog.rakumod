my class RuleLog is Metamodel::GrammarHOW {
    method find_method($type, $name) {
        say "find $name" if $name eq 'TOP' | 'word';
        callsame
    }
}
my module EXPORTHOW { }
EXPORTHOW.WHO.<grammar> = RuleLog;
