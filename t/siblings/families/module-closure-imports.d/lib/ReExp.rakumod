# Re-exports DynExp's shout, as JSON::Fast::Hyper re-exports from-json.
use DynExp;
sub EXPORT() { Map.new: '&shout' => &shout }
