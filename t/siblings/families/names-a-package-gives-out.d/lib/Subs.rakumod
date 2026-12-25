unit module Subs;
module EXPORT::a { OUR::{'&fa'} := sub { 'fa' }; }
module EXPORT::b { for 1 { OUR::{'&fb'} := sub { 'fb' } } }
module EXPORT::e { OUR::{'$sv'} := 5; OUR::<$dyn> := 42; our $plain = 7 }
