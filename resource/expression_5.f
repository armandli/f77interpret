      FUNCTION SUB1(A, B, C, D)
      IMPLICIT NONE
      INTEGER*4 A, B, C, D
      LOGICAL SUB1
      SUB1 = A .EQ. B + C .AND. C .LT. D .OR. D .EQ. 0

      RETURN
      END
