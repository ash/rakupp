unit module Login;
role Auth is export { }
class UserSession does Auth is export { has $.user; method logged-in { $!user.defined } }
enum Level is export <lo hi>;
subset Small is export of Int where * < 10;
class Plain is export { }
