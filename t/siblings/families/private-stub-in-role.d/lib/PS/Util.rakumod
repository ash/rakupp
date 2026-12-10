unit role PS::Util;

method !rows      { ... }
method !clone-rows { ... }

method count { self!rows.elems }
method copy  { self!clone-rows }
