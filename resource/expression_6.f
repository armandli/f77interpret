      SUBROUTINE SUB1(A, B, C, D)
      IMPLICIT NONE
      INTEGER*4 A, B, C, D
      INTEGER*4 SUB1
      SUB1 = A .AND. B + .NOT. C .OR. D

      RETURN
      END
