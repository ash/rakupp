# t/regression/exe-require-in-module-is-lazy.raku: a `require` in a sub.
unit module RakuppLazyRequire;
sub marker-loaded() is export { (%*ENV<RAKUPP_LOAD_MARKER> // '') eq 'loaded' }
sub load-marker() is export { require RakuppLoadMarker; RakuppLoadMarker::value() }
