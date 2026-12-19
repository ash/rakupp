class Data {
    has %!entries;
    method h() { %!entries }
    method frozen() { Map.new(key => 6) }
}

my $data = Data.new;
my $value = ($data.h<key> = 7);
say $value;
say $data.h<key>;

my $blocked = False;
{
    CATCH { default { $blocked = True } }
    $data.frozen<key> = 1;
}
say 'PASS' if $value == 7 && $data.h<key> == 7 && $blocked;
