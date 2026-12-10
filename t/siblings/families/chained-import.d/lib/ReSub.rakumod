use Base;
sub EXPORT { Map.new('&tr' => &tr, '&q' => &q, '&div' => &div, '&infix:<⊞>' => &infix:<⊞>, 'SPACE' => SPACE, '&term:<ℵ₀>' => &term:<ℵ₀>) }
