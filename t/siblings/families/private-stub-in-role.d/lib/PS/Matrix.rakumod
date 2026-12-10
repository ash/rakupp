use PS::Util;

unit class PS::Matrix does PS::Util;

has @!rows is built;
method !rows { @!rows }
