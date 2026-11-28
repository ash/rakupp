my @ops = split ' ', q{unicmp coll minmax lcm eqv le ge gt Z X xor orelse andthen notandthen fff ^ff ff^ (elem) (cont) (|) (&) (-) (^) ∈ ∪ ≤ ≠ +| +& ~| ?| +< %% ** <=> ... === =:= =~= ^^ ~ / := .= ^.. ..^ & max min does but div mod gcd before after cmp leg x xx o ∘ R+ Z+ X+ !eq !== !~~ ⊂ ∖ (<) ≡ < > <= >= != == eq ne && and or .. => = +=};
print "=== wi-many\nmy \@ops = ", join(", ", map { "q{$_}" } @ops), ";\n";
print q{for @ops -> $o { try EVAL "my \$r = (1, $o 3); 1"; print "$o=", ($! ?? $!.^name.subst(/'+{' .* $/, '').subst('X::', '') !! 'ok'), "\n" };}, "\n";
