C     Sequence association, reshaping, adjustable and automatic arrays
      REAL A(12), B(3, 4)
      INTEGER K(3)
      DO 10 I = 1, 12
   10 A(I) = I
      DO 20 J = 1, 4
      DO 20 I = 1, 3
   20 B(I, J) = 10 * I + J
      CALL WHOLE(A, 12)
      CALL TABLE(A, 3, 4)
      CALL TABLE(A(5), 2, 2)
      CALL TABLE(B(1, 2), 3, 2)
      CALL OPEN1(B(2, 2), 4)
      CALL OPEN2(B, 3, 4)
      CALL ZERO(A(4), 3)
      PRINT *, A
      K(1) = 2
      K(2) = 3
      K(3) = 4
      CALL LATER(A, K, 2)
      PRINT *, K
      PRINT *, TRACE(B, 3), TRACE(B(2, 2), 1)
      B(1, 1) = TRACE(B, 3)
      PRINT *, B
      CALL AUTO(3)
      CALL AUTO(0)
      CALL AUTO(-2)
      CALL AUTO(5)
      CALL BITS(1.0)
      CALL COPY((A))
      PRINT *, A(1)
      END
      SUBROUTINE WHOLE(A, N)
      DIMENSION A(N)
      PRINT *, A
      END
      SUBROUTINE TABLE(T, M, N)
      REAL T(M, N)
      PRINT *, T(M, 1), T(1, N), T
      T(1, 1) = T(1, 1) + 0.5
      END
C     the bound 1 is that of an array of unknown size
      SUBROUTINE OPEN1(A, N)
      DIMENSION A(1)
      PRINT *, (A(I), I = 1, N)
      END
      SUBROUTINE OPEN2(A, M, N)
      DIMENSION A(M, *)
      PRINT *, ((A(I, J), J = 1, N), I = 1, M)
      END
      SUBROUTINE ZERO(A, N)
      REAL A(0:N)
      DO 10 I = 0, N
   10 A(I) = 0
      END
C     the bounds are those on entry
      SUBROUTINE LATER(A, K, N)
      PARAMETER (M = 1)
      INTEGER K(N)
      REAL A(K(1), K(N) + M)
      K(1) = 9
      N1 = N
      PRINT *, A(2, 4), A(1, 3), A
      END
      FUNCTION TRACE(A, N)
      REAL A(N, N)
      TRACE = 0
      DO 10 I = 1, N
   10 TRACE = TRACE + A(I, I)
      END
      SUBROUTINE AUTO(N)
      REAL A(N), B(-N:N, 2)
      CHARACTER*2 C(N)
      DO 10 I = 1, N
      A(I) = I
      B(-I, 2) = -I
   10 C(I) = 'xyz'
      PRINT *, N, A, C, (B(-I, 2), I = 1, N)
      END
      SUBROUTINE BITS(I)
      PRINT *, I
      END
      SUBROUTINE COPY(A)
      REAL A(12)
      A(1) = 100
      PRINT *, A(1), A(12)
      END
