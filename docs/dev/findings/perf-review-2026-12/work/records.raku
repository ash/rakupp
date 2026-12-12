# Records: text lines parsed into objects, filtered, grouped, summed, sorted and
# printed. Classes with typed attributes, method calls, closures, hashes of
# arrays, string formatting: the shape of an ordinary reporting script.
class Order {
    has Int $.id;
    has Str $.customer;
    has Str $.region;
    has Num $.amount;
    has Int $.items;
    method unit-price { $!amount / $!items }
    method is-large   { $!amount > 500e0 }
    method label      { "$!customer/$!region#$!id" }
}

my @regions = <north south east west>;
my @lines = (1 .. 60_000).map: -> $i {
    join ',', $i, "cust{$i % 997}", @regions[$i % 4], (($i * 7919) % 100_000) / 100, 1 + $i % 9
};

my @orders = @lines.map: -> $line {
    my ($id, $customer, $region, $amount, $items) = $line.split(',');
    Order.new(id => +$id, :$customer, :$region, amount => $amount.Num, items => +$items)
};

my %by-region;
%by-region{.region}.push: $_ for @orders;

my %total;
my %large;
for @orders -> $o {
    %total{$o.customer} += $o.amount;
    %large{$o.region}++ if $o.is-large;
}

for %by-region.keys.sort -> $r {
    my @o   = %by-region{$r}.list;
    my $sum = @o.map(*.amount).sum;
    my $avg = @o.map(*.unit-price).sum / @o.elems;
    my $top = @o.sort(-*.amount).head(3).map(*.label).join(' ');
    printf "%-6s n=%d sum=%.2f avg-unit=%.3f large=%d top=%s\n",
        $r, @o.elems, $sum, $avg, %large{$r} // 0, $top;
}
my @best = %total.sort({ $^b.value <=> $^a.value || $^a.key cmp $^b.key }).head(5);
say .key, ' ', .value.fmt('%.2f') for @best;
