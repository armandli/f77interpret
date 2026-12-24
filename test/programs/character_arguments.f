C     CHARACTER dummies, functions and automatic variables
      CHARACTER*3 A(4), JOIN*6, W, STARS*4, FIRST
      EXTERNAL STARS, FIRST
      A(1) = 'abc'
      A(2) = 'def'
      A(3) = 'ghi'
      A(4) = 'jkl'
      CALL SHOW(A(2))
      CALL SHOW(A(2)(2:3))
      CALL SHOW('text' // A(1))
      CALL SHOW(A(1)(3:2))
      CALL FIXED(A(1))
      CALL PAIRS(A(2)(2:), 2)
      CALL PAIRS(A(2), 4)
      CALL TABLE(A, 4)
      PRINT *, A
      W = 'xyz'
      CALL SET(W(2:3))
      PRINT *, W
      PRINT *, JOIN('ab', 'cd'), '|', JOIN(JOIN('1', '2'), W), '|'
      PRINT *, STARS(2), '|', STARS(9), '|'
      CALL CALLS(STARS)
      CALL CALLS(FIRST)
      CALL AUTO(3)
      CALL AUTO(0)
      CALL AUTO(-1)
      CALL AUTO(7)
      IF (JOIN('a', 'b') .EQ. 'ab') PRINT *, 'equal'
      END
      SUBROUTINE SHOW(C)
      CHARACTER*(*) C
      PRINT *, '[', C, ']'
      END
      SUBROUTINE FIXED(C)
      CHARACTER*2 C
      PRINT *, '[', C, ']'
      C = 'QRST'
      END
      SUBROUTINE PAIRS(C, N)
      CHARACTER*(N) C(*)
      PRINT *, C(1), '|', C(2)
      C(2) = 'Z'
      END
      SUBROUTINE TABLE(C, N)
      CHARACTER*(*) C(N)
      PRINT *, C, C(3)(2:2)
      C(N)(2:) = '!!'
      END
      SUBROUTINE SET(C)
      CHARACTER*(*) C
      C = 'R'
      END
      CHARACTER*(*) FUNCTION JOIN(A, B)
      CHARACTER*(*) A, B
      JOIN = A // B
      END
      CHARACTER*(*) FUNCTION STARS(N)
      STARS = ' '
      DO 10 I = 1, N
      IF (I .GT. 4) RETURN
   10 STARS(I:I) = '*'
      END
      CHARACTER*3 FUNCTION FIRST(N)
      FIRST = 'one'
      IF (N .GT. 1) FIRST = 'more'
      END
      SUBROUTINE CALLS(F)
      CHARACTER*(*) F
      EXTERNAL F
      PRINT *, '<', F(1) // F(2), '>'
      END
      SUBROUTINE AUTO(N)
      CHARACTER*(N) C, D(2)*(2 * N)
      C = 'pqrstuvw'
      D(1) = C // C
      D(2) = 'end'
      PRINT *, C, '|', D, '|'
      END
