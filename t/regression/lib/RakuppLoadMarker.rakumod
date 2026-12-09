# t/regression/exe-require-in-module-is-lazy.raku: loading this module is
# what that test watches for.
unit module RakuppLoadMarker;
%*ENV<RAKUPP_LOAD_MARKER> = 'loaded';
our sub value() { 42 }
