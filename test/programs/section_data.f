C     Array sections in DATA (ADR-061).
      PROGRAM SECDAT
      INTEGER A(6), B(0:7), M(3,4), N(2,3), I, J, K, IR(4)
      REAL X(5)
      REAL*8 D(4)
      COMPLEX Z(3)
      LOGICAL L(4)
      CHARACTER*4 C(3), E(2)*3, G(2)
      PARAMETER (K = 2)
      DATA A(1:2) /1, 2/, A(3:) /3, 3*4/
      DATA B(::2), B(7:1:-2) /4*5, 6, 7, 8, 9/
      DATA M(2,:) /4*2/, M(1:3:2,1) /10, 30/, (M(1,I:I), I = 2, 4)
     &  /12, 13, 14/, M(3,2:K+2) /3*33/
      DATA (N(:,I), I = 3, 1, -1) /1, 2, 3, 4, 5, 6/
      DATA X(5:1:-1) /1, 2.5, 3D0, 4, 5/, D(:) /4*1.5/
      DATA Z(1:3:2), Z(2:2) /(1.0,2.0), (3.0,4.0), (5.0,6.0)/
      DATA L(4:1:-1) /.TRUE., 3*.FALSE./
      DATA C(:)(2:3) /'ab', 'c', 'def'/, C(1:3)(1:1) /3*'<'/
      DATA C(::1)(4:) /3*'>'/, E(1:2) /'xyz1', 'q'/
      DATA (G(I)(1:2), G(I:I)(3:4), I = 1, 2) /'gh', 'ij', 'kl', 'mn'/
      DATA IR(3:2), IR(:) /4*8/, J /4/
      PRINT *, A, B
      PRINT *, M
      PRINT *, N, IR, J
      PRINT *, X, D
      PRINT *, Z, L
      PRINT *, C, E, G
      END
