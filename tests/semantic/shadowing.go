package demo

var x int
var Forward = Later
const Later = 3

func shadowing() {
    x := x
    {
        x := 20
        capture := func() int { return x }
        _ = capture
        _ = x
    }
    _ = x
}
