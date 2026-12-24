C     Conversions, nested references, host variables, CHARACTER ones
      REAL*8 D, G
      INTEGER A(3), F0
      CHARACTER*3 C, H, W
      LOGICAL L, P
      G(D) = D * 2 + X
      F1(I) = I + 1
      F2(I) = F1(I) + F1(I + 1)
      F0(I) = I * 2
      F3(I) = F2(I) * F2(F0(I))
      H(C) = C(2:3) // 'ab'
      P(I, L) = L .AND. I .GT. A(I)
      Q(X, Y) = TWICE(X) - Y
      NONE() = K
      A(1) = 0
      A(2) = 5
      X = 3
      I = 77
      PRINT *, G(1D0), F1(4), F2(3), F3(2)
C     X is read when G is referenced
      X = 4
      PRINT *, G(G(1D0)), F3(I), I
      W = 'xyz'
      PRINT *, H(W), H('QRSTU'), H(H(W)) // '!'
      PRINT *, P(1, .TRUE.), P(2, .TRUE.), P(1, .FALSE.)
      PRINT *, Q(Q(1.0, 2.0), Q(3.0, 4.0)), X
      K = 5
      PRINT *, NONE()
      CALL CHANGE(G(1D0), H('abc'), F0(5))
      CALL OWN(2)
      END
      FUNCTION TWICE(X)
      TWICE = X * 2
      X = -1
      END
      SUBROUTINE CHANGE(D, C, I)
      REAL*8 D
      CHARACTER*(*) C
      PRINT *, D, C, I
      D = 0
      C = 'QQQ'
      I = 4
      PRINT *, D, C, I
      END
C     its own F1, with a dummy argument of the unit
      SUBROUTINE OWN(N)
      F1(X) = X * N + TWICE(X)
      PRINT *, F1(1.5)
      END
