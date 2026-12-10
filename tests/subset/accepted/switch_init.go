package main

func f(n int) {
    switch x := n + 1; x {
    case 0: return
    }
    switch x := n; {
    case x > 0: return
    }
}
