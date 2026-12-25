C     initial values through the names of EQUIVALENCE groups
      PROGRAM EQDATA
      INTEGER I(4), J, K(2), L(2)
      REAL X
      CHARACTER*8 C, C3*3, F*4, G(3)*2
      CHARACTER*6 P
      EQUIVALENCE (I(2), J), (I(3), K), (X, IX)
      EQUIVALENCE (C, C3, L), (F, IF), (G(2), P(3:3))
      DATA I(1) /1/, J /2/, K /3, 4/
      DATA X /1.0/
      DATA C3 /'abc'/, L(2) /5/
      DATA F(2:2) /'A'/
      DATA G /'g1', 'g2', 'g3'/, P /'g1g2g3'/
      INTEGER M(100), N(50), NN
      EQUIVALENCE (M(51), N), (M(60), NN)
      DATA (M(IQ), IQ = 48, 62) /15*9/, N(10) /9/, NN /9/
      DOUBLE PRECISION D(2)
      INTEGER ID(4)
      EQUIVALENCE (D, ID)
      DATA D(2) /1.0D0/, ID(1) /0/
      LOGICAL T
      EQUIVALENCE (T, IT)
      DATA T /.TRUE./
      PRINT *, I, J, K
      PRINT *, X, IX
      PRINT *, (ICHAR(C(IQ:IQ)), IQ = 1, 8)
      PRINT *, (ICHAR(F(IQ:IQ)), IQ = 1, 4), IF
      PRINT *, G, P
      PRINT *, M(50), M(51), N(50), NN
      PRINT *, D, ID
      PRINT *, T, IT
      END
