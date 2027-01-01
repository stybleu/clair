// Courbe de lissage cubique appliquée à des hauteurs normalisées.
@export
absolue def relief(hauteurs: ptr[float32], sortie: ptr[float32], n: int, gain: float32) {
    for i in range(n) {
        let h = hauteurs[i]
        sortie[i] = gain * h * h * (3.0 - 2.0 * h)
    }
}

@export
absolue def relief64(hauteurs: ptr[float], sortie: ptr[float], n: int, gain: float) {
    for i in range(n) {
        let h = hauteurs[i]
        sortie[i] = gain * h * h * (3.0 - 2.0 * h)
    }
}
