unit module URole;
role URole { method hi { "hi from " ~ self.^name } }
our sub make { (class :: does URole {}).new }
