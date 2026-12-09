unit module ReqImport;
module Inner { sub inner-ex() is export { "inner" } }
import Inner;
sub use-import() is export { inner-ex() }
