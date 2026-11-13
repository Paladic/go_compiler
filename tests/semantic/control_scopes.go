package demo

func scopes(n int, ch chan int, input any) {
    if init := n; init > 0 { _ = init } else { _ = init }
    for i := 0; i < n; i++ { _ = i }
    for _, element := range []int{n} { _ = element }
    switch value := input.(type) {
    case int: _ = value
    case string: _ = value
    default: _ = value
    }
    select {
    case value, ok := <-ch: _, _ = value, ok
    default:
    }
}
